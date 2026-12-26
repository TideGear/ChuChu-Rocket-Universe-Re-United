#pragma once
struct ICall { const char* name; void** fn; void* thunk; }; extern const ICall g_icalls[];
