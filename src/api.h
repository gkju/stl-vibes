#pragma once
#ifdef _WIN32
#define V_EXPORT __declspec(dllexport)
#else
#define V_EXPORT __attribute__((visibility("default")))
#endif
