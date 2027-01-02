// Where the game's own functions, metadata slots and fields are, for each version this project supports. build.sh passes
// -DCCR_GAME_130 for Mac 1.3.0. Every ARM64 build is iOS 1.3.0 (iPhone, iPad, Android). Otherwise it is Mac 1.2.1.
#pragma once
#include <stdint.h>
#if defined(__aarch64__) && !defined(CCR_GAME_130)
#define CCR_GAME_130 1
#endif

namespace at {
using A = uint32_t;
#if defined(__aarch64__)                                     // iOS 1.3.0
constexpr A SetState = 0x12b96a0, SetStateMethod = 0x1e866b8;                                                   // Hardlight.Utils.StateMachine<SettingsPage.State>.SetState
constexpr A MetagameStateClass = 0x1e75af8, GetMetagameManager = 0x12ba6bc, GetMetagameManagerMethod = 0x1e86758, GraphsInZoneOrder = 0xe68c00, GetGraphState = 0xe65e0c,
            ListClear = 0x11641f4, AchievementListClearMethod = 0x1e829b8, AddAchievements = 0xd3ec70, AchievementsOnLogin = 0xd3f154, StoreGameResult = 0xe6bd3c;
#elif defined(CCR_GAME_130)                                  // Mac 1.3.0
constexpr A SetState = 0x9eaf80, SetStateMethod = 0x1381190;
constexpr A MetagameStateClass = 0x13703c8, GetMetagameManager = 0x9ebfb0, GetMetagameManagerMethod = 0x1381230, GraphsInZoneOrder = 0x2b9640, GetGraphState = 0x2b5a40,
            ListClear = 0xea1910, AchievementListClearMethod = 0x137d490, AddAchievements = 0x43e9e0, AchievementsOnLogin = 0x43eb10, StoreGameResult = 0x2bc420;
constexpr A LobbyBaseOnShow = 0x822c30, AuthenticateCallback = 0xff6e40;                                        // GameCenterPlatform.AuthenticateCallbackWrapper
constexpr A InputModuleClass = 0x136f538, AllSelectables = 0x6844d0, GetGameObject = 0x743250, Evaluate = 0x67d7d0, // HLSelectable.EvaluateAndTransitionToSelectionState
            AlreadySelecting = 0x6abe90, CurrentSelected = 0x6abdd0, SetSelected = 0x69d750, ModuleEventSystem = 0x69ddb0, CurrentEventSystem = 0x6abad0, CurrentInputModule = 0x6abd90,
            IsObjectSelected = 0x726e90, MousePosition = 0x1010500, ProcessMouseEvent = 0x7285c0;
constexpr A kFocused = 0xd8, kIsInteractable = 0x2c8;                                                            // HLInputModule.m_CurrentFocusedGameObject, HLSelectable.IsInteractable in the class's method table
#else                                                        // Mac 1.2.1
constexpr A SetState = 0xb2cbe0, SetStateMethod = 0x18aace0;
constexpr A LobbyBaseOnShow = 0x2db5b0, AuthenticateCallback = 0x12d1530;
constexpr A InputModuleClass = 0x189a040, AllSelectables = 0x497fe0, GetGameObject = 0x9db4b0, Evaluate = 0x491170,
            AlreadySelecting = 0x761460, CurrentSelected = 0x75ecd0, SetSelected = 0x75ed20, ModuleEventSystem = 0x75f4a0, CurrentEventSystem = 0x7611a0, CurrentInputModule = 0x75ec90,
            IsObjectSelected = 0x77f590, MousePosition = 0x9e7e80, ProcessMouseEvent = 0x780e10;
constexpr A kFocused = 0x70, kIsInteractable = 0x2b8;
#endif
#ifdef CCR_GAME_130
constexpr A kMachine = 0xf8;                                 // SettingsPage.m_stateMachine
#else
constexpr A kMachine = 0xf0;
#endif
constexpr A kLastSelected = 0xc0, kPointerInside = 0xa8;     // HLInputModule.m_lastKnownSelectedGameObject, HLSelectable.IsPointerInside
}
