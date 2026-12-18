#pragma once

#include <windows.h>

enum class PopupKind { Information, Warning, Error, Shortcuts, Cleanup };

struct PopupContent {
    PopupKind kind;
    const wchar_t* title;
    const wchar_t* body;
    const wchar_t* heading = nullptr;
    const wchar_t* paths = nullptr;
    const wchar_t* showPaths = nullptr;
};

// 同步显示弹框，只有用户明确选择「移入回收站」时返回 true。
bool showPopup(HWND owner, const PopupContent& content);
