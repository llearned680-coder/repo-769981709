#pragma once
#include "stdafx.h"
#include <time.h>

inline void ALifeDiagLog(const char* format, ...)
{
    string4096 buffer;
    va_list mark;
    va_start(mark, format);
    _vsnprintf(buffer, sizeof(buffer) - 1, format, mark);
    va_end(mark);

    Msg("! [ALifeDiag] %s", buffer);

    string_path file_name;
    FS.update_path(file_name, "$logs$", "alife_diagnostic.log");

    FILE* f = fopen(file_name, "a");
    if (f)
    {
        time_t rawtime;
        time(&rawtime);
        struct tm* timeinfo = localtime(&rawtime);
        char time_str[64];
        strftime(time_str, sizeof(time_str), "%H:%M:%S", timeinfo);
        
        fprintf(f, "[%s] %s\n", time_str, buffer);
        fclose(f);
    }
}