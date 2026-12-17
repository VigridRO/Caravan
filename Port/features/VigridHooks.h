// Hook points for Vigrid's client windows (CARAVAN_VIGRID_UI).
//
// The windows themselves live in the private submodule Port/vigrid; this
// header and the empty stub (VigridHooksStub.cpp, built when the option is
// off) are all the public fork carries. Call sites, each in Source/ inside
// #if defined(RODECOMP_PORT) so the matching x86 build never sees them:
//
//   Port/app/ClientMain.cpp                 VigridInit before WinMain,
//                                           VigridShutdown after it returns
//   Client/Mode/GameMode.cpp                VigridGameTick, CGameMode::Run,
//                                           first thing in each loop pass
//   Network/Connection/Connection.cpp       VigridOnClientSend, CConnection::Send,
//                                           before the packet id is obfuscated
//   Client/Application/ApplicationWindow.cpp
//                                           VigridSwallowKeyDown, WndProc's
//                                           WM_KEYDOWN, before the client's
//                                           hotkeys (ProcessKeyDown)
#pragma once

#include <cstdint>

struct sockaddr_in;

// Once, before the client starts: register the windows, start the bridge.
void VigridInit();

// Once, after the client returns: stop the bridge (joins its thread).
void VigridShutdown();

// Every pass of the game mode's loop, on the main thread: deliver the
// bridge's replies and pushes to the windows.
void VigridGameTick();

// Every packet the client sends to a server, with that connection's address,
// before the id is obfuscated. Reads the map login; never changes `data`.
void VigridOnClientSend(const sockaddr_in* peer, int bytes, const void* data);

// Every WM_KEYDOWN the game window gets (wParam, lParam), before the client
// looks it up in its hotkey table. True keeps the key from the client: the
// Ctrl+Shift+A / Ctrl+Shift+D chord opens Vigrid's windows, and the client,
// whose table holds one modifier, would also fire the player's Shift+A /
// Shift+D binding.
bool VigridSwallowKeyDown(std::uintptr_t key, std::intptr_t keyData);
