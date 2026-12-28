-- Loaded by the client as any addon: what runs here is not secure code.
ScriptedWorldFiles_Loaded = issecure() and "secure" or "tainted"

-- A file of the extension calls this one.
function ScriptedWorldFiles_Called()
    ScriptedWorldFiles_Caller = issecure() and "secure" or "tainted"
end

-- The addon asks for files itself, through the function of the extension.
ScriptedWorldFiles_Answer = ScriptedWorld_Load("Packed_One", "Interface\\AddOns\\Packed_One\\Core.lua")

-- Again where the extension works as the client does, before and after a script error there, and by an event it signals.
ScriptedWorldFiles_Aside = ScriptedWorld_Aside("Interface\\AddOns\\Packed_One\\Core.lua")
ScriptedWorldFiles_Raised = tostring(pcall(ScriptedWorld_Aside)) .. " " .. ScriptedWorld_Aside("Interface\\AddOns\\Packed_One\\Core.lua")
ScriptedWorld_Signal("Packed_Late")
