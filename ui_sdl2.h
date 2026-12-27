#ifndef UI_SDL2_H
#define UI_SDL2_H

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <stdbool.h>

SDL_Texture* load_texture(SDL_Renderer* renderer, const char* path);
void draw_text(SDL_Renderer* renderer, TTF_Font* font, int x, int y, const char* text, SDL_Color color);
bool DrawButton(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* btn_texture, SDL_Rect bounds, const char* text, int mouse_x, int mouse_y,
                bool mouse_clicked);

int render_sdl_main_menu(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int menu_state, char save_labels[3][128],
                         int mouse_x, int mouse_y, bool mouse_clicked);
int render_sdl_hq(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int hq_state, int mouse_x, int mouse_y,
                  bool mouse_clicked);
int render_sdl_embark(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                      bool mouse_clicked);
int render_sdl_expedition(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int exp_state, int mouse_x, int mouse_y,
                          bool mouse_clicked);
int render_sdl_briefing(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                        bool mouse_clicked);
int render_sdl_game_over(SDL_Renderer* renderer, TTF_Font* font, SDL_Texture* bg_tex, SDL_Texture* btn_tex, int mouse_x, int mouse_y,
                         bool mouse_clicked);
void clear_text_cache(void);
#endif