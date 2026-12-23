/* The MIT License (MIT)
 *
 * Copyright (c) 2021 Stefano Trettel
 *
 * Software repository: MoonUSB, https://github.com/stetre/moonusb
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "internal.h"

static int freehotplug(lua_State *L, ud_t *ud)
    {
    hotplug_t *hotplug = (hotplug_t*)ud->handle;
    context_t *context = ud->context;
//  freechildren(L, _MT, ud);
    if(!freeuserdata(L, ud, "hotplug")) return 0;
    libusb_hotplug_deregister_callback(context, hotplug->cb_handle);
    Free(L, hotplug);
    return 0;
    }

typedef struct {
    context_t *context;
    device_t *device;
    libusb_hotplug_event event;
    hotplug_t *hotplug;
} hotplugargs_t;

static int RunCallback(lua_State *L)
    {
    hotplugargs_t *args = (hotplugargs_t*)lua_touserdata(L, 1);
    hotplug_t *hotplug = args->hotplug;
    ud_t *ud = userdata(hotplug);
    if(!ud) return unexpected(L);
    if(hotplug->registering)
        {
        if(hotplug->failed || hotplug->finished) return 0;
        hotplug->failed = 1; /* unless we get to the end */
        }
    pushhotplug(L, hotplug); /* keeps ud alive if the callback deletes this hotplug */
    lua_rawgeti(L, LUA_REGISTRYINDEX, ud->ref1);
    pushcontext(L, args->context);
    if(!userdata(args->device)) /* new device, create it */
        newdevice(L, args->context, args->device); /* this also pushes the device on the stack */
    else
        pushdevice(L, args->device);
    pushhotplugevent(L, args->event);
    lua_call(L, 3, 1);
    if(!IsValid(ud)) return 0; /* deleted by the callback */
    if(hotplug->registering) /* cb_handle is not known yet, see Hotplug_register() */
        {
        hotplug->failed = 0;
        hotplug->finished = lua_toboolean(L, -1);
        }
    else if(lua_toboolean(L, -1)) /* true -> deregister the callback, i.e. delete this hotplug */
        ud->destructor(L, ud);
    return 0;
    }

static int Callback(context_t *context, device_t *device, libusb_hotplug_event event, void *user_data)
    {
    hotplugargs_t args;
    args.context = context;
    args.device = device;
    args.event = event;
    args.hotplug = (hotplug_t*)user_data;
    runcallback(RunCallback, &args, 1);
    return 0; /* returning 1 would cause the callback to be dereferenced */
    }

static int Hotplug_register(lua_State *L)
    {
    ud_t *ud;
    int ec, ref = LUA_NOREF;
    hotplug_t *hotplug;
    context_t *context = checkcontext(L, 1, NULL);
    int events = checkhotplugevent(L, 2); //libusb_hotplug_event  
    int enumerate = optboolean(L, 4, 0);
    int vendor_id = luaL_optinteger(L, 5, LIBUSB_HOTPLUG_MATCH_ANY);
    int product_id = luaL_optinteger(L, 6, LIBUSB_HOTPLUG_MATCH_ANY);
    int dev_class = luaL_optinteger(L, 7, LIBUSB_HOTPLUG_MATCH_ANY);
    int flags = enumerate ? LIBUSB_HOTPLUG_ENUMERATE : 0;
    if(!lua_isfunction(L, 3)) 
        return argerror(L, 3, ERR_FUNCTION);
    Reference(L, 3, ref);
    hotplug = Malloc(L, sizeof(hotplug_t));
    ud = newuserdata(L, hotplug, HOTPLUG_MT, "hotplug");
    ud->parent_ud = userdata(context);
    ud->destructor = freehotplug;
    ud->context = context;
    ud->ref1 = ref;
    /* Note: if the LIBUSB_HOTPLUG_ENUMERATE flag is set, the callback is executed
     * repeatedly (once per attached device) before the register function returns, so
     * we must create the userdata before registering the callback.
     */
    hotplug->registering = 1;
    ec = libusb_hotplug_register_callback(context, events, flags, vendor_id, product_id, 
	    dev_class, (libusb_hotplug_callback_fn) Callback, hotplug, &(hotplug->cb_handle));
    if(ec)
        { ud->destructor(L, ud); CheckError(L, ec); return 0; }
    hotplug->registering = 0;
    if(hotplug->failed)
        {
        ud->destructor(L, ud);
        aftercallbacks(L);
        return luaL_error(L, "error in the hotplug callback"); /* registered by a callback */
        }
    if(hotplug->finished)
        ud->destructor(L, ud);
    aftercallbacks(L);
    return 1;
    }

DESTROY_FUNC(hotplug)

static const struct luaL_Reg ContextMethods[] = 
    {
        { "hotplug_register", Hotplug_register },
        { NULL, NULL } /* sentinel */
    };

static const struct luaL_Reg Methods[] = 
    {
        { "deregister", Destroy },
        { NULL, NULL } /* sentinel */
    };

static const struct luaL_Reg MetaMethods[] = 
    {
        { "__gc",  Destroy },
        { NULL, NULL } /* sentinel */
    };

static const struct luaL_Reg Functions[] = 
    {
        { NULL, NULL } /* sentinel */
    };

void moonusb_open_hotplug(lua_State *L)
    {
    udata_define(L, HOTPLUG_MT, Methods, MetaMethods);
    udata_addmethods(L, CONTEXT_MT, ContextMethods);
    luaL_setfuncs(L, Functions, 0);
    }

