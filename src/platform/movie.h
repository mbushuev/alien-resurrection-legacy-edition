#pragma once
#include <SDL3/SDL.h>

void movie_init(void);
void movie_tick(SDL_GPUDevice *dev, SDL_AudioStream *audio, bool enabled, bool turbo);
void movie_stop(void);
bool movie_external(void);
bool movie_wide(void);
bool movie_present(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, int width, int height);
