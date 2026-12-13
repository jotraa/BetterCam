#pragma once
void Log_Init(const char* path);
void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void Log_Tick();   // writes buffered lines out at most once a second
