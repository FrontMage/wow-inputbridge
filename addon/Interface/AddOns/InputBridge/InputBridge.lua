local PREFIX = "|cFF33CCFFInputBridge|r "

InputBridgeDB = InputBridgeDB or {}
local defaults = {
  enabled = true,
  bind_ip = "0.0.0.0",
  bind_port = 38442,
  poll_interval = 0.03,
}

local state = {
  initialized = false,
  chat_hooked = false,
  ime_focus = false,
  ime_box = nil,
  ime_box_name = "",
  last_ime_seq = 0,
  update_acc = 0,
  pending_text = nil,
  pending_submit = false,
}

local notify_native_focus

local base64_index = {}
do
  local alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
  local i
  for i = 1, string.len(alphabet) do
    base64_index[string.sub(alphabet, i, i)] = i - 1
  end
end

local function msg(text)
  if DEFAULT_CHAT_FRAME and text then
    DEFAULT_CHAT_FRAME:AddMessage(PREFIX .. tostring(text))
  end
end

local function ensure_defaults()
  if InputBridgeDB.enabled == nil then InputBridgeDB.enabled = defaults.enabled end
  if not InputBridgeDB.bind_ip or InputBridgeDB.bind_ip == "" then InputBridgeDB.bind_ip = defaults.bind_ip end
  if type(InputBridgeDB.bind_port) ~= "number" then InputBridgeDB.bind_port = defaults.bind_port end
  if type(InputBridgeDB.poll_interval) ~= "number" then InputBridgeDB.poll_interval = defaults.poll_interval end
  if InputBridgeDB.poll_interval < 0.01 then InputBridgeDB.poll_interval = 0.01 end
end

local function native_ok_value(ret)
  if ret == nil then return false end
  if ret == true or ret == 1 or ret == "1" then return true end
  if tonumber(ret) and tonumber(ret) ~= 0 then return true end
  return false
end

local function base64_decode(data)
  if not data or data == "" then
    return ""
  end
  local bytes = {}
  local quartet = {}
  local qn = 0
  local len = string.len(data)
  local i

  for i = 1, len do
    local ch = string.sub(data, i, i)
    if ch == "=" or base64_index[ch] ~= nil then
      qn = qn + 1
      quartet[qn] = ch
      if qn == 4 then
        local a = base64_index[quartet[1]] or 0
        local b = base64_index[quartet[2]] or 0
        local c = base64_index[quartet[3]] or 0
        local d = base64_index[quartet[4]] or 0
        local n = (a * 262144) + (b * 4096) + (c * 64) + d
        local b1 = math.mod(math.floor(n / 65536), 256)
        local b2 = math.mod(math.floor(n / 256), 256)
        local b3 = math.mod(n, 256)
        table.insert(bytes, string.char(b1))
        if quartet[3] ~= "=" then
          table.insert(bytes, string.char(b2))
        end
        if quartet[4] ~= "=" then
          table.insert(bytes, string.char(b3))
        end
        qn = 0
      end
    end
  end

  return table.concat(bytes)
end

local function parse_json_int(s, key)
  if not s or s == "" then
    return nil
  end
  local pattern = "\"" .. key .. "\"%s*:%s*(-?%d+)"
  local value = string.match(s, pattern)
  if not value then
    return nil
  end
  return tonumber(value)
end

local function parse_json_string(s, key)
  if not s or s == "" then
    return nil
  end
  local pattern = "\"" .. key .. "\"%s*:%s*\"([^\"]*)\""
  return string.match(s, pattern)
end

local function set_ime_focus(box, box_name)
  state.ime_focus = box and true or false
  state.ime_box = box
  state.ime_box_name = box_name or ""
end

local function resolve_box_name(box)
  if not box then
    return ""
  end
  if box.GetName then
    local name = box:GetName()
    if name and name ~= "" then
      return name
    end
  end
  return "EditBox"
end

local function is_supported_editbox(box)
  if not box then
    return false
  end

  if box.GetObjectType then
    local ok, object_type = pcall(function() return box:GetObjectType() end)
    if ok and object_type and object_type ~= "EditBox" then
      return false
    end
  end

  if box.SetText == nil or box.GetText == nil then
    return false
  end

  if box.IsVisible then
    local ok_visible, visible = pcall(function() return box:IsVisible() end)
    if not ok_visible or not visible then
      return false
    end
  end

  if box.HasFocus then
    local ok_focus, focused = pcall(function() return box:HasFocus() end)
    if not ok_focus or not focused then
      return false
    end
  end

  local name = resolve_box_name(box)
  if not name or name == "" or name == "EditBox" then
    return false
  end

  return true
end

local function get_keyboard_focus_box()
  if not GetCurrentKeyBoardFocus then
    return nil
  end

  local ok, box = pcall(GetCurrentKeyBoardFocus)
  if not ok or not box then
    return nil
  end

  if not is_supported_editbox(box) then
    return nil
  end
  return box
end

local function sync_focus(box)
  local name = resolve_box_name(box)
  if state.ime_box == box and state.ime_box_name == name then
    return
  end
  set_ime_focus(box, name)
  notify_native_focus(box ~= nil, name)
end

notify_native_focus = function(focus, box_name)
  if not InputBridge_NativeSetFocus then
    return
  end
  local ok = pcall(InputBridge_NativeSetFocus, focus and 1 or 0, tostring(box_name or ""))
  if not ok then
    -- keep silent; focus notify should never break input path
  end
end

local function hook_chat_editbox()
  if state.chat_hooked then
    return
  end
  if not ChatFrameEditBox then
    return
  end

  local box = ChatFrameEditBox
  local box_name = box:GetName() or "ChatFrameEditBox"
  local orig_on_focus_gained = box:GetScript("OnEditFocusGained")
  local orig_on_focus_lost = box:GetScript("OnEditFocusLost")
  local orig_on_show = box:GetScript("OnShow")
  local orig_on_hide = box:GetScript("OnHide")
  local orig_on_escape = box:GetScript("OnEscapePressed")

  box:SetScript("OnShow", function()
    if orig_on_show then
      orig_on_show()
    end
    sync_focus(box)
  end)

  box:SetScript("OnHide", function()
    if orig_on_hide then
      orig_on_hide()
    end
    if state.ime_box == box then
      sync_focus(nil)
    end
  end)

  box:SetScript("OnEditFocusGained", function()
    if orig_on_focus_gained then
      orig_on_focus_gained()
    end
    sync_focus(box)
  end)

  box:SetScript("OnEditFocusLost", function()
    if state.ime_box == box then
      sync_focus(nil)
    end
    if orig_on_focus_lost then
      orig_on_focus_lost()
    end
  end)

  box:SetScript("OnEscapePressed", function()
    if state.ime_box == box then
      sync_focus(nil)
    end
    if orig_on_escape then
      orig_on_escape()
    else
      box:Hide()
    end
  end)

  state.chat_hooked = true
end

local function resolve_ime_target_box()
  local focus_box = get_keyboard_focus_box()
  if focus_box then
    sync_focus(focus_box)
    return focus_box
  end

  if state.ime_box then
    return state.ime_box
  end
  if ChatFrameEditBox then
    if ChatFrameEditBox.Show and not ChatFrameEditBox:IsVisible() then
      ChatFrameEditBox:Show()
    end
    if ChatFrameEditBox.SetFocus then
      ChatFrameEditBox:SetFocus()
    end
    sync_focus(ChatFrameEditBox)
    return ChatFrameEditBox
  end
  return nil
end

local function insert_ime_text(text, submit)
  if not text or text == "" then
    return false
  end

  local box = resolve_ime_target_box()
  if not box then
    return false
  end

  if box.Insert then
    box:Insert(text)
  else
    local current = box:GetText() or ""
    box:SetText(current .. text)
    if box.SetCursorPosition then
      box:SetCursorPosition(string.len(current .. text))
    end
  end

  if submit then
    local handled = false
    local on_enter = box.GetScript and box:GetScript("OnEnterPressed") or nil
    if on_enter then
      local old_this = this
      local old_arg1 = arg1
      this = box
      arg1 = "ENTER"
      local ok = pcall(on_enter)
      this = old_this
      arg1 = old_arg1
      handled = ok
    end

    if not handled and box == ChatFrameEditBox and ChatEdit_SendText then
      ChatEdit_SendText(ChatFrameEditBox)
    end

    if box.ClearFocus then
      box:ClearFocus()
    end
    -- Force state sync when focus-lost callback is skipped.
    if state.ime_box == box then
      sync_focus(nil)
    end
  end

  return true
end

local function poll_focus_state()
  local focus_box = get_keyboard_focus_box()
  if focus_box then
    sync_focus(focus_box)
    return
  end
  if state.ime_box ~= nil then
    sync_focus(nil)
  end
end

local function process_pending()
  if not state.pending_text or state.pending_text == "" then
    return
  end
  if insert_ime_text(state.pending_text, state.pending_submit) then
    state.pending_text = nil
    state.pending_submit = false
  end
end

local function process_ime_import()
  local raw = nil

  if InputBridge_NativePollIme then
    local ok, ret = pcall(InputBridge_NativePollIme)
    if ok then
      raw = ret
    end
  end

  if not raw or raw == "" then
    return
  end

  local seq = parse_json_int(raw, "seq")
  if not seq or seq <= 0 or seq == state.last_ime_seq then
    return
  end
  state.last_ime_seq = seq

  local text_b64 = parse_json_string(raw, "text_b64")
  if not text_b64 or text_b64 == "" then
    return
  end

  local text = base64_decode(text_b64)
  if not text or text == "" then
    return
  end

  local submit = parse_json_int(raw, "submit")
  local ok_insert = insert_ime_text(text, submit and submit ~= 0)
  if not ok_insert then
    state.pending_text = text
    state.pending_submit = submit and submit ~= 0
  end
end

local function native_init(bind_ip, bind_port)
  if not InputBridge_NativeInit then
    return false
  end
  local ok, ret = pcall(InputBridge_NativeInit, bind_ip, bind_port)
  if not ok then
    return false
  end
  return native_ok_value(ret)
end

local function init_bridge(ip, port)
  if ip and ip ~= "" then
    InputBridgeDB.bind_ip = tostring(ip)
  end
  if port then
    local p = math.floor(tonumber(port) or 0)
    if p >= 1024 and p <= 65535 then
      InputBridgeDB.bind_port = p
    end
  end
  if not InputBridgeDB.enabled then
    return false
  end
  return native_init(InputBridgeDB.bind_ip, InputBridgeDB.bind_port)
end

local function report_status()
  msg(string.format(
    "enabled=%s bind=%s:%d nativeInit=%s nativePoll=%s nativePing=%s imeFocus=%s imeBox=%s pending=%s",
    tostring(InputBridgeDB.enabled),
    tostring(InputBridgeDB.bind_ip),
    tonumber(InputBridgeDB.bind_port) or 0,
    tostring(InputBridge_NativeInit ~= nil),
    tostring(InputBridge_NativePollIme ~= nil),
    tostring(InputBridge_NativePing ~= nil),
    tostring(state.ime_focus),
    tostring(state.ime_box_name or ""),
    tostring(state.pending_text ~= nil)
  ))
end

local function cmd_ping()
  if not InputBridge_NativePing then
    msg("native ping unavailable")
    return
  end
  local ok, ret = pcall(InputBridge_NativePing)
  msg(string.format("native ping ok=%s ret=%s", tostring(ok), tostring(ret)))
end

local function command_handler(input)
  local raw_input = tostring(input or "")
  local cmd, arg = string.match(raw_input, "^(%S+)%s*(.-)$")
  cmd = string.lower(tostring(cmd or "status"))
  arg = arg or ""

  if cmd == "status" then
    report_status()
    return
  end

  if cmd == "ping" then
    cmd_ping()
    return
  end

  if cmd == "init" then
    local ip, port = string.match(arg or "", "^(%S+)%s+(%d+)$")
    if not ip then
      ip = InputBridgeDB.bind_ip
      port = InputBridgeDB.bind_port
    end
    local ok = init_bridge(ip, port)
    msg(string.format("init ok=%s bind=%s:%s", tostring(ok), tostring(ip), tostring(port)))
    return
  end

  msg("commands: /inputbridge status | /inputbridge ping | /inputbridge init [ip] [port]")
end

local frame = CreateFrame("Frame", "InputBridgeFrame")
frame:RegisterEvent("PLAYER_ENTERING_WORLD")
frame:SetScript("OnEvent", function()
  ensure_defaults()
  hook_chat_editbox()

  if event == "PLAYER_ENTERING_WORLD" and not state.initialized then
    state.initialized = true
    if InputBridgeDB.enabled then
      local ok = init_bridge(InputBridgeDB.bind_ip, InputBridgeDB.bind_port)
      if ok then
        msg("bridge initialized")
      else
        msg("bridge backend unavailable")
      end
    end
  end
end)

frame:SetScript("OnUpdate", function()
  if not InputBridgeDB.enabled then
    return
  end
  state.update_acc = state.update_acc + (arg1 or 0)
  if state.update_acc < InputBridgeDB.poll_interval then
    return
  end
  state.update_acc = 0

  hook_chat_editbox()
  poll_focus_state()
  process_pending()
  process_ime_import()
end)

SLASH_INPUTBRIDGE1 = "/inputbridge"
SlashCmdList["INPUTBRIDGE"] = command_handler
