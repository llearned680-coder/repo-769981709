#pragma once
#include "stdafx.h"
#include <time.h>
#include <stdarg.h>
#include <stdio.h>
#include <mutex>

// Hardened A-Life diagnostics logger.
//  * the message is always NUL-terminated (plain _vsnprintf leaves the buffer
//    unterminated when the text is truncated -> Msg("%s") over-read);
//  * thread-safe: A-Life/Lua can run on the game-logic worker thread, while the old
//    code used localtime() (static buffer) and an unguarded fopen/fclose;
//  * identical messages are throttled (10 s). Warnings that fire every update tick
//    (e.g. "commander is NULL") used to open, write and close a file on EVERY call;
//  * the amount of lines written to the file is capped for a session.
inline void ALifeDiagLog(const char* format, ...)
{
    string4096 buffer;
    va_list mark;
    va_start(mark, format);
    _vsnprintf_s(buffer, sizeof(buffer), _TRUNCATE, format, mark);
    va_end(mark);

    struct Slot { unsigned long long hash; unsigned long long last_ms; unsigned suppressed; };
    static std::mutex guard;
    static Slot slots[64] = {};
    static unsigned lines_written = 0;
    const unsigned long long throttle_ms = 10000ull;
    const unsigned max_file_lines = 20000u;

    unsigned long long hash = 1469598103934665603ull; // FNV-1a
    for (const char* p = buffer; *p; ++p)
    {
        hash ^= (unsigned char)*p;
        hash *= 1099511628211ull;
    }

    const unsigned long long now = GetTickCount64();
    unsigned suppressed = 0;
    bool write_file = false;
    {
        std::lock_guard<std::mutex> lock(guard);
        Slot& slot = slots[hash % 64];
        if (slot.hash == hash && now - slot.last_ms < throttle_ms)
        {
            ++slot.suppressed;
            return;
        }
        suppressed = (slot.hash == hash) ? slot.suppressed : 0;
        slot.hash = hash;
        slot.last_ms = now;
        slot.suppressed = 0;
        write_file = lines_written < max_file_lines;
        if (write_file)
            ++lines_written;
    }

    if (suppressed)
        Msg("! [ALifeDiag] %s (+%u identical messages suppressed)", buffer, suppressed);
    else
        Msg("! [ALifeDiag] %s", buffer);

    if (!write_file)
        return;

    string_path file_name;
    FS.update_path(file_name, "$logs$", "alife_diagnostic.log");

    std::lock_guard<std::mutex> lock(guard);
    FILE* f = fopen(file_name, "a");
    if (f)
    {
        time_t rawtime;
        time(&rawtime);
        struct tm timeinfo;
        char time_str[64] = "??:??:??";
        if (localtime_s(&timeinfo, &rawtime) == 0)
            strftime(time_str, sizeof(time_str), "%H:%M:%S", &timeinfo);

        if (suppressed)
            fprintf(f, "[%s] %s (+%u identical messages suppressed)\n", time_str, buffer, suppressed);
        else
            fprintf(f, "[%s] %s\n", time_str, buffer);
        fclose(f);
    }
}
