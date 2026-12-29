#pragma once

// The client has no voice chat. The interface and the servers still name it: its Lua functions and console variables
// answer as a client with voice turned off, and its server messages are read and dropped.

namespace VoiceChat {

// The message a client sends when it enters the world: two zeros, no voice and no microphone.
void SendSessionEnable();

void RegisterScriptFunctions();
void UnregisterScriptFunctions();
void RegisterMessageHandlers();
void ClearMessageHandlers();

} // namespace VoiceChat
