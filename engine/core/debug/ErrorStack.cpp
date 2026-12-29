#include <cstdint>
#include <cstring>
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/memory/MemoryStorm.h"
#include "engine/core/memory/TempBuffer.h"
#include "engine/core/text/String.h"

bool Toundra::Debug::g_ErrorStackEnabled = true;

bool Toundra::Debug::ErrorStackRecord::FindCategoryCode(int32_t category, int32_t code) {
    bool found = false;

    for (ErrorStackRecord* record = this; record; record = record->m_prev) {
        if (record->m_category == category && record->m_code == code) {
            found = true;
        }
    }

    return found;
}

bool Toundra::Debug::ErrorStackRecord::FindCategory(int32_t category) {
    bool found = false;

    for (ErrorStackRecord* record = this; record; record = record->m_prev) {
        if (record->m_category == category) {
            found = true;
        }
    }

    return found;
}

const char* Toundra::Debug::ErrorStackAsText(ErrorStackRecord* stack) {
    return stack ? stack->m_flattened : "";
}

Toundra::Debug::ErrorStackRecord* Toundra::Debug::AddErrorToStack(ErrorStackRecord* stack, int32_t errCode, const char* errStr, int32_t category) {
    if (!g_ErrorStackEnabled) {
        return nullptr;
    }

    uint32_t strBytes = (errStr ? static_cast<uint32_t>(strlen(errStr)) : 0) + 1;
    int32_t level;
    const char* prevText;

    if (stack) {
        prevText = stack->m_flattened;
        level = stack->m_level + 1;
    } else {
        level = 0;
        prevText = "";
    }

    uint32_t bytes = strBytes + (prevText ? static_cast<uint32_t>(strlen(prevText)) : 0) + 100;
    Toundra::Memory::TempBuffer<char, 2048> buffer(bytes);
    Toundra::String::Format(buffer.m_data, bytes, "[%d] err=%d text=%s\n%s", level, errCode, errStr, prevText);
    uint32_t flatBytes = (buffer.m_data ? static_cast<uint32_t>(strlen(buffer.m_data)) : 0) + 1;

    ErrorStackRecord* record = static_cast<ErrorStackRecord*>(Toundra::Memory::Allocate(sizeof(ErrorStackRecord)));
    record->m_code = errCode;
    record->m_prev = stack;
    record->m_level = level;
    record->m_category = category;
    record->m_str = static_cast<char*>(Toundra::Memory::Allocate(strBytes));
    Toundra::String::Copy(record->m_str, errStr, strBytes);
    record->m_flattened = static_cast<char*>(Toundra::Memory::Allocate(flatBytes));
    Toundra::String::Copy(record->m_flattened, buffer.m_data, flatBytes);

    ErrorStackRecord* head;

    if (stack) {
        ErrorStackRecord* prev = stack->m_prev;
        ErrorStackRecord swap;
        Toundra::String::MemCopy(&swap, stack, sizeof(swap));
        Toundra::String::MemCopy(stack, record, sizeof(swap));
        Toundra::String::MemCopy(record, &swap, sizeof(swap));
        stack->m_prev = record;
        record->m_prev = prev;
        head = stack;
    } else {
        head = record;
    }

    if (head->m_level >= 16) {
        ErrorStackRecord* node = record;

        while (node->m_prev->m_prev) {
            node = node->m_prev;
        }

        Toundra::Memory::Free(node->m_prev->m_flattened);
        Toundra::Memory::Free(node->m_prev->m_str);
        Toundra::Memory::Free(node->m_prev);
        node->m_prev = nullptr;
    }

    return head;
}

void Toundra::Debug::FreeErrorStack(ErrorStackRecord* stack) {
    while (stack) {
        ErrorStackRecord* prev = stack->m_prev;
        Toundra::Memory::Free(stack->m_flattened);
        Toundra::Memory::Free(stack->m_str);
        Toundra::Memory::Free(stack);
        stack = prev;
    }
}
