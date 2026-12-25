#pragma once
#include <cstddef>
#include <string>
#include <vector>

// Luauスクリプトのコンパイル共通処理（LuauEngineとPackagerで共有する）。
//
// 既定の最適化は 2。スクリプト実行は luaL_sandboxthread で safeenv になるため、
// Global.Field は GETIMPORT でロード時に一度だけ解決され、以後 __index が呼ばれない。
// ライブ値や、アクセスごとに新しい値を返すフィールドを持つグローバルは
// mutableGlobals に登録し、この import 最適化を無効にする。
// エンジンが上書きした assert / tostring は disabledBuiltins で FASTCALL しない。
namespace LuauCompile {

// エンジンが常にInstanceを公開するグローバル名。
const std::vector<std::string>& instanceGlobals();

// luau_compileと同じ戻り値（失敗時は先頭バイト0+エラー文。free()で解放する）。
// extraMutableGlobalsにはsetGlobalInstanceで登録した任意名のグローバルを渡す。
char* compile(const std::string& source, size_t& bytecodeSize,
              const std::vector<std::string>& extraMutableGlobals = {});

} // namespace LuauCompile
