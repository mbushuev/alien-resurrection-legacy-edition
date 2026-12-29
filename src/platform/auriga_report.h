#pragma once
#include "settings.h"
#include "../render/render.h"

extern const char *auriga_report_dir;
extern bool auriga_capture;
void auriga_report_start(void);
void auriga_report_frame(long frame, uint64_t previous, uint64_t ready,
                         uint64_t submitted, uint64_t end, uint64_t period,
                         uint64_t thread_us, RenderPerf perf);
void auriga_report_snapshot(void);
void auriga_report_finish(SDL_Window *window, const Settings *settings,
                          double target, bool vsync, bool complete);
