--[[
KOBrowser: starts the browser (../../../kobrowser/run.sh, i.e. .adds/kobrowser
on Kobo and /mnt/us/kobrowser on Kindle) and gets out of its way:

  1. releases every input device (the browser reads the touchscreen itself),
  2. switches the screen to portrait (the browser draws unrotated),
  3. starts `run.sh run`, which freezes KOReader (SIGSTOP) while the browser
     owns the screen and unfreezes it when the browser exits,
  4. reopens the input devices, restores the rotation and repaints.

KOReader's own per-model touch quirks are passed to the browser, so taps land
where they should on every device KOReader supports.
]]

local Device = require("device")
local Dispatcher = require("dispatcher")
local InfoMessage = require("ui/widget/infomessage")
local InputDialog = require("ui/widget/inputdialog")
local NetworkMgr = require("ui/network/manager")
local UIManager = require("ui/uimanager")
local WidgetContainer = require("ui/widget/container/widgetcontainer")
local ffi = require("ffi")
local lfs = require("libs/libkoreader-lfs")
local logger = require("logger")
local _ = require("gettext")

pcall(ffi.cdef, "int getpid(void);")

-- First entry of the Tools menu, in the file browser and in the reader.
for _, mod in ipairs({ "ui/elements/filemanager_menu_order", "ui/elements/reader_menu_order" }) do
    local ok, order = pcall(require, mod)
    if ok and type(order) == "table" and type(order.tools) == "table"
            and order.tools[1] ~= "kobrowser" then
        table.insert(order.tools, 1, "kobrowser")
    end
end

local Browser = WidgetContainer:extend{
    name = "kobrowser",
    is_doc_only = false,
}

function Browser:init()
    Dispatcher:registerAction("kobrowser", {
        category = "none", event = "OpenKOBrowser",
        title = _("KOBrowser"), general = true,
    })
    self.ui.menu:registerToMainMenu(self)
end

function Browser:runtimeDir()
    -- <base>/koreader/plugins/kobrowser.koplugin -> <base>/kobrowser
    -- (self.path is usually relative to KOReader's directory, the cwd)
    local path = self.path or ""
    if path:sub(1, 1) ~= "/" then
        path = lfs.currentdir() .. "/" .. path:gsub("^%./", "")
    end
    local base = path:match("^(.*)/[^/]+/plugins/[^/]+/?$")
    return base and (base .. "/kobrowser")
end

function Browser:addToMainMenu(menu_items)
    menu_items.kobrowser = {
        text = _("KOBrowser"),
        sorting_hint = "tools",
        sub_item_table = {
            {
                -- The home page is set in the browser: menu > Browser settings.
                text = _("Open home page"),
                callback = function() self:launch() end,
            },
            {
                text = _("Open URL…"),
                callback = function() self:askURL() end,
            },
        },
    }
end

local function input(title, value, button, on_ok)
    local dialog
    dialog = InputDialog:new{
        title = title,
        input = value,
        input_type = "text",
        buttons = {{
            { text = _("Cancel"), id = "close", callback = function() UIManager:close(dialog) end },
            { text = button, is_enter_default = true, callback = function()
                local text = dialog:getInputText()
                UIManager:close(dialog)
                if text and text ~= "" then
                    if not text:match("^%a[%w+.-]*:") then text = "https://" .. text end
                    on_ok(text)
                end
            end },
        }},
    }
    UIManager:show(dialog)
    dialog:onShowKeyboard()
end

function Browser:askURL()
    input(_("Open URL"), G_reader_settings:readSetting("kobrowser_last_url") or "", _("Open"),
        function(url)
            G_reader_settings:saveSetting("kobrowser_last_url", url)
            self:launch(url)
        end)
end

function Browser:onOpenKOBrowser()
    self:launch()
end

function Browser:launch(url)
    local dir = self:runtimeDir()
    if not dir or not lfs.attributes(dir .. "/run.sh", "mode") then
        UIManager:show(InfoMessage:new{
            text = _("KOBrowser not found. Expected:\n") .. tostring(dir),
        })
        return
    end
    NetworkMgr:runWhenOnline(function() self:start(dir, url) end)
end

local function flag(v) return v and 1 or 0 end

function Browser:start(dir, url)
    if self.running then return end
    self.running = true
    local tmp = Device:isKindle() and "/var/tmp" or "/tmp"
    local done = tmp .. "/kobrowser.done"
    os.remove(done)

    -- Close menus first so they aren't the last thing left on screen.
    if self.ui.menu.onCloseFileManagerMenu then pcall(self.ui.menu.onCloseFileManagerMenu, self.ui.menu) end
    if self.ui.menu.onCloseReaderMenu then pcall(self.ui.menu.onCloseReaderMenu, self.ui.menu) end
    UIManager:flushSettings()

    -- The browser draws unrotated.
    local rotation = Device.screen:getRotationMode()
    if rotation ~= 0 then Device.screen:setRotationMode(0) end

    -- Let go of the touchscreen and buttons (KOReader grabs them exclusively).
    local paths = {}
    for path in pairs(Device.input.opened_devices or {}) do table.insert(paths, path) end
    Device.input:teardown()
    logger.info("browser: released input devices", table.concat(paths, " "))

    local env = string.format(
        "KO_PID=%d FBDEV_TOUCH_SWAP_XY=%d FBDEV_TOUCH_MIRROR_X=%d FBDEV_TOUCH_MIRROR_Y=%d",
        ffi.C.getpid(), flag(Device.touch_switch_xy),
        flag(Device.touch_mirrored_x), flag(Device.touch_mirrored_y))
    local arg = url and string.format(" '%s'", (url:gsub("'", "%%27"))) or ""
    os.execute(string.format("(%s sh '%s/run.sh' run%s; touch '%s') </dev/null >/dev/null 2>&1 &",
        env, dir, arg, done))

    local function poll()
        if not lfs.attributes(done, "mode") then
            UIManager:scheduleIn(0.5, poll)
            return
        end
        os.remove(done)
        for _, path in ipairs(paths) do
            local ok, err = pcall(Device.input.open, Device.input, path)
            if not ok then logger.warn("browser: reopening", path, "failed:", err) end
        end
        if rotation ~= 0 then Device.screen:setRotationMode(rotation) end
        self.running = false
        UIManager:setDirty("all", "full")
        logger.info("browser: back in KOReader")
    end
    UIManager:scheduleIn(1, poll)
end

return Browser
