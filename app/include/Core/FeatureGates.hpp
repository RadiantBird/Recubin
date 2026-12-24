#pragma once

// 1.0 では Process（C++ DLL）とその実験的 SDK、および Roblox 変換を閉じる。
// 実装を戻すときは、対応するマクロをコンパイル時に 1 へ上書きする。
#ifndef RCBN_ENABLE_PROCESS
#define RCBN_ENABLE_PROCESS 0
#endif

#ifndef RCBN_ENABLE_ROBLOX_CONVERSION
#define RCBN_ENABLE_ROBLOX_CONVERSION 0
#endif
