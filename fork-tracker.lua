--[[
MIT License

Copyright (c) 2026 The OneLuaPro project authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

-------------------------------------------------------------------------------
FORK-TRACKER: lists new commits in all forks of a GitHub repository
-------------------------------------------------------------------------------
The script scans the whole fork network of MY_REPO, from the original
repository down to forks of forks. For every fork that was pushed to since the
last review it lists the commits that MY_REPO does not have.

The date of the last review is a constant below. Set it to the current date
once you have looked at the result. It does not depend on your own commits.

The GitHub token is read from the environment variable GITHUB_TOKEN. It needs
no permissions, because the script only reads public data.

Usage: lua fork-tracker.lua [--since <YYYY-MM-DD>]
]]--

local MY_REPO = "OneLuaPro/moonusb"
local REVIEWED = "2026-12-23"

local API = "https://api.github.com"
local PAGE_SIZE = 100
local TIMEOUT = 30              -- s

local argparse = require "argparse"
local curl = require "cURL"
local json = require "cjson"

local function quit(message)
   io.stderr:write("fork-tracker: ", message, "\n")
   os.exit(1)
end

local parser = argparse("fork-tracker",
   "Lists commits in the fork network that " .. MY_REPO .. " does not have")
parser:option("--since", "Only forks pushed to since this date (YYYY-MM-DD)",
              REVIEWED)
local since = parser:parse().since
if not since:match "^%d%d%d%d%-%d%d%-%d%d$" then
   quit("the date must have the form YYYY-MM-DD: " .. since)
end

local token = os.getenv "GITHUB_TOKEN"
if not token or token == "" then
   quit "the environment variable GITHUB_TOKEN is not set"
end

-- Returns the decoded answer, or nil and a message if GitHub refuses this
-- request only. cURL checks certificate and host name; NATIVE_CA makes it use
-- the certificates of Windows.
local function get(path)
   local parts = {}
   local request = curl.easy {
      url = API .. path,
      timeout = TIMEOUT,
      followlocation = true,
      useragent = "fork-tracker",
      httpheader = {
         "Accept: application/vnd.github+json",
         "Authorization: Bearer " .. token,
      },
      writefunction = function(part)
         parts[#parts + 1] = part
         return #part
      end,
   }
   request:setopt_ssl_options(curl.SSLOPT_NATIVE_CA)
   local ok, err = pcall(request.perform, request)
   local status = ok and request:getinfo_response_code()
   request:close()
   if not ok then quit(tostring(err)) end

   local decoded, answer = pcall(json.decode, table.concat(parts))
   if status == 200 and decoded then return answer end
   local message = "HTTP status " .. status
   if decoded and type(answer) == "table" and answer.message then
      message = message .. ", " .. answer.message
   end
   -- wrong token or too many requests: every other request would fail, too
   if status == 401 or status == 403 or status == 429 then quit(message) end
   return nil, message
end

local function must(answer, message)
   if not answer then quit(message) end
   return answer
end

-- Calls visit for every direct and indirect fork of a repository.
local function eachFork(parent, visit)
   local page = 1
   repeat
      local forks = must(get(("/repos/%s/forks?per_page=%d&page=%d")
                             :format(parent, PAGE_SIZE, page)))
      for _, fork in ipairs(forks) do
         visit(fork, parent)
         if fork.forks_count > 0 then eachFork(fork.full_name, visit) end
      end
      page = page + 1
   until #forks < PAGE_SIZE
end

local function escape(branch)
   return (branch:gsub("[^%w%-%._~/]", function(char)
      return ("%%%02X"):format(char:byte())
   end))
end

local mine = must(get("/repos/" .. MY_REPO))
local checked, changed = 0, 0

local function report(repo, parent)
   if repo.full_name == mine.full_name then return end
   checked = checked + 1
   -- a date is less than every time stamp of the same day
   if type(repo.pushed_at) ~= "string" or repo.pushed_at < since then
      return                    -- never pushed to, or not since the review
   end
   changed = changed + 1

   print(("\n%s%s, pushed %s"):format(repo.full_name,
      parent and " (fork of " .. parent .. ")" or "",
      repo.pushed_at:sub(1, 10)))
   local range = ("%s:%s...%s:%s"):format(
      mine.owner.login, escape(mine.default_branch),
      repo.owner.login, escape(repo.default_branch))
   local comparison, message =
      get("/repos/" .. mine.full_name .. "/compare/" .. range)
   if not comparison then
      print("   cannot be compared: " .. message)
      return
   end

   local listed = 0
   for _, item in ipairs(comparison.commits) do
      local date = item.commit.committer.date
      if date >= since then
         listed = listed + 1
         local subject = item.commit.message:match "^[^\r\n]*"
         print(("   %s  %s  %s"):format(date:sub(1, 10), item.sha:sub(1, 7),
                                        (subject:gsub("%c", " "))))
      end
   end
   if listed == 0 then
      print("   no new commit in the branch " .. repo.default_branch)
   end
   local older = comparison.total_commits - listed
   if older > 0 then
      print(("   older commits that %s does not have: %d")
            :format(mine.full_name, older))
   end
   if comparison.total_commits > 0 then
      print("   https://github.com/" .. mine.full_name .. "/compare/" .. range)
   end
end

local origin = mine.source or mine
print(("Fork network of %s, changes since %s"):format(origin.full_name, since))
if origin ~= mine then
   report(must(get("/repos/" .. origin.full_name)))
end
eachFork(origin.full_name, report)
print(("\n%d repositories checked, %d with changes"):format(checked, changed))
