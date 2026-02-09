/* File: main-sdl.c */

/* Purpose: SDL2 graphical display backend for TomeNET */

/*
 * This file replaces the X11 backend (main-x11.c) on macOS,
 * allowing the client to run without XQuartz.
 *
 * Uses SDL2 for windowing and rendering, SDL_ttf for font rendering.
 * Keyboard input is translated to X11 keysym encoding so the game's
 * macro system works unchanged.
 */

#include "angband.h"

#ifdef USE_SDL

#include <SDL.h>
#include <SDL_ttf.h>


/*
 * Forward declarations
 */
static errr CheckEvent_sdl(bool wait);


/* -------------------------------------------------------------------- */
/*  SDL-to-X11 keysym mapping                                           */
/* -------------------------------------------------------------------- */

/*
 * X11 keysym values for special keys.
 * The game's macro system encodes special keys as:
 *   \x1F [N][S][O][M] _ HEXKEYSYM \r
 * where N=Ctrl, S=Shift, O=Alt, M=Meta(unused).
 * We must produce X11 keysym hex values so existing macros work.
 */
#define XK_BackSpace    0xFF08
#define XK_Tab          0xFF09
#define XK_Return       0xFF0D
#define XK_Pause        0xFF13
#define XK_Scroll_Lock  0xFF14
#define XK_Escape       0xFF1B
#define XK_Home         0xFF50
#define XK_Left         0xFF51
#define XK_Up           0xFF52
#define XK_Right        0xFF53
#define XK_Down         0xFF54
#define XK_Page_Up      0xFF55
#define XK_Page_Down    0xFF56
#define XK_End          0xFF57
#define XK_Insert       0xFF63
#define XK_Num_Lock     0xFF7F
#define XK_KP_Enter     0xFF8D
#define XK_KP_Multiply  0xFFAA
#define XK_KP_Add       0xFFAB
#define XK_KP_Subtract  0xFFAD
#define XK_KP_Decimal   0xFFAE
#define XK_KP_Divide    0xFFAF
#define XK_KP_0         0xFFB0
#define XK_KP_1         0xFFB1
#define XK_KP_2         0xFFB2
#define XK_KP_3         0xFFB3
#define XK_KP_4         0xFFB4
#define XK_KP_5         0xFFB5
#define XK_KP_6         0xFFB6
#define XK_KP_7         0xFFB7
#define XK_KP_8         0xFFB8
#define XK_KP_9         0xFFB9
#define XK_F1           0xFFBE
#define XK_F2           0xFFBF
#define XK_F3           0xFFC0
#define XK_F4           0xFFC1
#define XK_F5           0xFFC2
#define XK_F6           0xFFC3
#define XK_F7           0xFFC4
#define XK_F8           0xFFC5
#define XK_F9           0xFFC6
#define XK_F10          0xFFC7
#define XK_F11          0xFFC8
#define XK_F12          0xFFC9
#define XK_Delete       0xFFFF

/*
 * Map an SDL_Keycode to an X11 keysym.
 * Returns 0 if no mapping (not a special key).
 */
static unsigned long sdl_to_x11_keysym(SDL_Keycode key)
{
	switch (key) {
	case SDLK_BACKSPACE:    return XK_BackSpace;
	case SDLK_TAB:          return XK_Tab;
	case SDLK_RETURN:       return XK_Return;
	case SDLK_PAUSE:        return XK_Pause;
	case SDLK_SCROLLLOCK:   return XK_Scroll_Lock;
	case SDLK_ESCAPE:       return XK_Escape;
	case SDLK_HOME:         return XK_Home;
	case SDLK_LEFT:         return XK_Left;
	case SDLK_UP:           return XK_Up;
	case SDLK_RIGHT:        return XK_Right;
	case SDLK_DOWN:         return XK_Down;
	case SDLK_PAGEUP:       return XK_Page_Up;
	case SDLK_PAGEDOWN:     return XK_Page_Down;
	case SDLK_END:          return XK_End;
	case SDLK_INSERT:       return XK_Insert;
	case SDLK_DELETE:       return XK_Delete;
	case SDLK_NUMLOCKCLEAR: return XK_Num_Lock;
	case SDLK_KP_ENTER:     return XK_KP_Enter;
	case SDLK_KP_MULTIPLY:  return XK_KP_Multiply;
	case SDLK_KP_PLUS:      return XK_KP_Add;
	case SDLK_KP_MINUS:     return XK_KP_Subtract;
	case SDLK_KP_PERIOD:    return XK_KP_Decimal;
	case SDLK_KP_DIVIDE:    return XK_KP_Divide;
	/* KP_0..9 are handled directly as ASCII digits in handle_sdl_keypress() */
	case SDLK_F1:           return XK_F1;
	case SDLK_F2:           return XK_F2;
	case SDLK_F3:           return XK_F3;
	case SDLK_F4:           return XK_F4;
	case SDLK_F5:           return XK_F5;
	case SDLK_F6:           return XK_F6;
	case SDLK_F7:           return XK_F7;
	case SDLK_F8:           return XK_F8;
	case SDLK_F9:           return XK_F9;
	case SDLK_F10:          return XK_F10;
	case SDLK_F11:          return XK_F11;
	case SDLK_F12:          return XK_F12;
	default:                return 0;
	}
}

/*
 * Check if an SDL_Keycode is a modifier key (should be ignored)
 */
static bool is_modifier_key(SDL_Keycode key)
{
	switch (key) {
	case SDLK_LSHIFT: case SDLK_RSHIFT:
	case SDLK_LCTRL:  case SDLK_RCTRL:
	case SDLK_LALT:   case SDLK_RALT:
	case SDLK_LGUI:   case SDLK_RGUI:
	case SDLK_CAPSLOCK:
	case SDLK_NUMLOCKCLEAR:
		return TRUE;
	default:
		return FALSE;
	}
}


/* -------------------------------------------------------------------- */
/*  Term data structure                                                  */
/* -------------------------------------------------------------------- */

typedef struct term_data term_data;
struct term_data {
	term t;

	SDL_Window *window;
	SDL_Renderer *renderer;
	SDL_Texture *backbuf;    /* Persistent render target texture */
	Uint32 window_id;

	int rows, cols;

	cptr title;

	/* Font info */
	TTF_Font *font;
	int font_wid;
	int font_hgt;

	/* Glyph cache: pre-rendered character textures.
	 * Indexed by [color_index][char_value - 32].
	 * Covers chars 32..255 (224 entries) x 256 colors.
	 * Chars 0..31 (control chars) are drawn as solid blocks instead. */
#define GLYPH_FIRST 32
#define GLYPH_COUNT 224
	SDL_Texture *glyph_cache[256][GLYPH_COUNT];
	bool glyph_cache_valid;

#ifdef USE_GRAPHICS
	SDL_Texture *gfx_main;   /* Tileset: normal pixels opaque, mask pixels transparent */
	SDL_Texture *gfx_fg;     /* FG mask: white where FG mask, transparent elsewhere */
#endif
};

/*
 * Array of term_data's (one per window)
 */
static term_data data[ANGBAND_TERM_MAX];

/*
 * Font file path (resolved once, used to open per-window fonts)
 */
static char sdl_font_path[1024];

/*
 * Default font size (from main window config or fallback)
 */
static int sdl_default_pt_size = 16;

/*
 * Color table in SDL format
 */
static SDL_Color sdl_colors[256];

/*
 * Track which term_data is "active" for TERM_XTRA_LEVEL
 */
static term_data *active_td = NULL;

/*
 * Flag: suppress SDL_TEXTINPUT after we handle a key in KEYDOWN
 */
static bool suppress_text_input = FALSE;

#ifdef USE_GRAPHICS
/*
 * Graphics tileset state
 */
static int gfx_tile_wid = 0;          /* Tile pixel width (from tileset name) */
static int gfx_tile_hgt = 0;          /* Tile pixel height */
static int gfx_tiles_per_row = 0;     /* Tiles per row in tileset image */
static SDL_Surface *gfx_surface_main = NULL;  /* Processed tileset (mask pixels → transparent) */
static SDL_Surface *gfx_surface_fg = NULL;    /* FG mask (white where FG mask, else transparent) */
#endif


/* -------------------------------------------------------------------- */
/*  Utility functions                                                    */
/* -------------------------------------------------------------------- */

/*
 * Find term_data by SDL window ID. Returns NULL if not found.
 */
static term_data *term_data_from_window_id(Uint32 wid)
{
	int i;
	for (i = 0; i < ANGBAND_TERM_MAX; i++) {
		if (data[i].window && data[i].window_id == wid)
			return &data[i];
	}
	return NULL;
}

/*
 * Get the index of a term_data in the data[] array.
 */
static int term_data_index(term_data *td)
{
	return (int)(td - data);
}

/*
 * Initialize SDL color table from client_color_map[] (the OS-independent
 * color definitions), matching what X11/Win backends do.
 * Also populates color_table[] so TERM_XTRA_REACT can update from it later.
 */
static void init_colors(void)
{
	int i;
	u32b c;

	/* Copy from client_color_map[] to both color_table[] and sdl_colors[] */
	for (i = 0; i < CLIENT_PALETTE_SIZE; i++) {
		c = client_color_map[i];
		color_table[i][1] = (c >> 16) & 0xFF;
		color_table[i][2] = (c >> 8) & 0xFF;
		color_table[i][3] = c & 0xFF;
	}

	for (i = 0; i < 256; i++) {
		sdl_colors[i].r = color_table[i][1];
		sdl_colors[i].g = color_table[i][2];
		sdl_colors[i].b = color_table[i][3];
		sdl_colors[i].a = 255;
	}
}


/* -------------------------------------------------------------------- */
/*  Graphics tileset loading                                              */
/* -------------------------------------------------------------------- */

#ifdef USE_GRAPHICS

/*
 * Load BMP tileset and process mask colors into two SDL_Surfaces:
 *   gfx_surface_main - actual artwork pixels (mask pixels transparent)
 *   gfx_surface_fg   - white where FG mask was (transparent elsewhere)
 *
 * Returns 0 on success, -1 on failure (sets use_graphics=0).
 */
static int init_graphics_sdl(void)
{
	char dir_path[1024], filename[1024];
	SDL_Surface *raw, *conv;
	int x, y, w, h, i;
	Uint32 *src_pixels, *main_pixels, *fg_pixels;
	Uint32 transparent, fg_white;

	/* Parse tile dimensions from tileset name (e.g. "16x24sv") */
	if (2 != sscanf(graphic_tiles, "%dx%d", &gfx_tile_wid, &gfx_tile_hgt)) {
		sprintf(use_graphics_errstr, "Couldn't extract tile dimensions from: %s", graphic_tiles);
		fprintf(stderr, "SDL GFX: %s\n", use_graphics_errstr);
		use_graphics = 0;
		use_graphics_err = 101;
		return -1;
	}
	if (gfx_tile_wid <= 0 || gfx_tile_hgt <= 0) {
		sprintf(use_graphics_errstr, "Invalid tile dimensions: %dx%d", gfx_tile_wid, gfx_tile_hgt);
		fprintf(stderr, "SDL GFX: %s\n", use_graphics_errstr);
		use_graphics = 0;
		use_graphics_err = 102;
		return -1;
	}

	/* Initialize directory paths (sets ANGBAND_DIR_XTRA etc.) */
	init_stuff();

	/* Initialize subtileset mapping */
	for (i = 0; i < MAX_GFX_TILES; i++) c_subtileset[i] = -1;

	/* Build tileset file path */
	path_build(dir_path, 1024, ANGBAND_DIR_XTRA, "graphics");
	path_build(filename, 1024, dir_path, graphic_tiles);
	strcat(filename, ".bmp");

	fprintf(stderr, "SDL GFX: Loading tileset %s (%dx%d tiles)\n",
	        filename, gfx_tile_wid, gfx_tile_hgt);

	/* Load BMP */
	raw = SDL_LoadBMP(filename);
	if (!raw) {
		sprintf(use_graphics_errstr, "Failed to load %s: %s", filename, SDL_GetError());
		fprintf(stderr, "SDL GFX: %s\n", use_graphics_errstr);
		use_graphics = 0;
		use_graphics_err = 103;
		return -1;
	}

	/* Convert to RGBA8888 for consistent pixel access */
	conv = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA8888, 0);
	SDL_FreeSurface(raw);
	if (!conv) {
		sprintf(use_graphics_errstr, "Failed to convert surface: %s", SDL_GetError());
		fprintf(stderr, "SDL GFX: %s\n", use_graphics_errstr);
		use_graphics = 0;
		use_graphics_err = 104;
		return -1;
	}

	w = conv->w;
	h = conv->h;

	gfx_tiles_per_row = w / gfx_tile_wid;
	if (gfx_tiles_per_row <= 0) {
		sprintf(use_graphics_errstr, "Image too small for tile width %d", gfx_tile_wid);
		fprintf(stderr, "SDL GFX: %s\n", use_graphics_errstr);
		SDL_FreeSurface(conv);
		use_graphics = 0;
		use_graphics_err = 105;
		return -1;
	}

	/* Create two output surfaces (same size, RGBA8888) */
	gfx_surface_main = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA8888);
	gfx_surface_fg = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA8888);
	if (!gfx_surface_main || !gfx_surface_fg) {
		fprintf(stderr, "SDL GFX: Failed to create processing surfaces\n");
		SDL_FreeSurface(conv);
		if (gfx_surface_main) { SDL_FreeSurface(gfx_surface_main); gfx_surface_main = NULL; }
		if (gfx_surface_fg) { SDL_FreeSurface(gfx_surface_fg); gfx_surface_fg = NULL; }
		use_graphics = 0;
		use_graphics_err = 106;
		return -1;
	}

	/* Precompute pixel values in RGBA8888 format */
	transparent = SDL_MapRGBA(gfx_surface_main->format, 0, 0, 0, 0);
	fg_white = SDL_MapRGBA(gfx_surface_fg->format, 255, 255, 255, 255);

	/* Process each pixel: classify as BG mask, FG mask, or normal artwork */
	SDL_LockSurface(conv);
	SDL_LockSurface(gfx_surface_main);
	SDL_LockSurface(gfx_surface_fg);

	src_pixels = (Uint32 *)conv->pixels;
	main_pixels = (Uint32 *)gfx_surface_main->pixels;
	fg_pixels = (Uint32 *)gfx_surface_fg->pixels;

	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			int idx = y * (conv->pitch / 4) + x;
			Uint8 r, g, b, a_unused;
			Uint32 px = src_pixels[idx];

			SDL_GetRGBA(px, conv->format, &r, &g, &b, &a_unused);

			if (r == GFXMASK_BG_R && g == GFXMASK_BG_G && b == GFXMASK_BG_B) {
				/* Background mask: transparent in both */
				main_pixels[y * (gfx_surface_main->pitch / 4) + x] = transparent;
				fg_pixels[y * (gfx_surface_fg->pitch / 4) + x] = transparent;
			}
#ifdef GRAPHICS_BG_MASK
			else if (r == GFXMASK_BG2_R && g == GFXMASK_BG2_G && b == GFXMASK_BG2_B) {
				/* Secondary BG mask: transparent in UG_NORMAL mode */
				main_pixels[y * (gfx_surface_main->pitch / 4) + x] = transparent;
				fg_pixels[y * (gfx_surface_fg->pitch / 4) + x] = transparent;
			}
#endif
			else if (r == GFXMASK_FG_R && g == GFXMASK_FG_G && b == GFXMASK_FG_B) {
				/* Foreground mask: transparent in main, white in fg */
				main_pixels[y * (gfx_surface_main->pitch / 4) + x] = transparent;
				fg_pixels[y * (gfx_surface_fg->pitch / 4) + x] = fg_white;
			} else {
				/* Normal artwork pixel: opaque in main, transparent in fg */
				main_pixels[y * (gfx_surface_main->pitch / 4) + x] =
				    SDL_MapRGBA(gfx_surface_main->format, r, g, b, 255);
				fg_pixels[y * (gfx_surface_fg->pitch / 4) + x] = transparent;
			}
		}
	}

	SDL_UnlockSurface(gfx_surface_fg);
	SDL_UnlockSurface(gfx_surface_main);
	SDL_UnlockSurface(conv);
	SDL_FreeSurface(conv);

	fprintf(stderr, "SDL GFX: Tileset loaded (%dx%d image, %d tiles per row)\n",
	        w, h, gfx_tiles_per_row);
	return 0;
}

/*
 * Create per-term GPU textures from the processed tileset surfaces.
 * Each term has its own renderer, so needs its own textures.
 * Returns 0 on success.
 */
static int sdl_create_gfx_textures(term_data *td)
{
	if (!gfx_surface_main || !gfx_surface_fg || !td->renderer) return -1;

	td->gfx_main = SDL_CreateTextureFromSurface(td->renderer, gfx_surface_main);
	if (!td->gfx_main) {
		fprintf(stderr, "SDL GFX: Failed to create main texture: %s\n", SDL_GetError());
		return -1;
	}
	SDL_SetTextureBlendMode(td->gfx_main, SDL_BLENDMODE_BLEND);

	td->gfx_fg = SDL_CreateTextureFromSurface(td->renderer, gfx_surface_fg);
	if (!td->gfx_fg) {
		fprintf(stderr, "SDL GFX: Failed to create fg mask texture: %s\n", SDL_GetError());
		SDL_DestroyTexture(td->gfx_main);
		td->gfx_main = NULL;
		return -1;
	}
	SDL_SetTextureBlendMode(td->gfx_fg, SDL_BLENDMODE_BLEND);

	return 0;
}

/*
 * Hook for "Term_pict" - draw a graphical tile at grid position (x, y).
 */
static errr Term_pict_sdl(int x, int y, byte a, char32_t c)
{
	term_data *td = (term_data *)(Term->data);
	int tile_idx;
	SDL_Rect src, dst;

	if (!td->gfx_main || !td->gfx_fg) return 1;

	/* Resolve animated/extended colours */
	a = term2attr(a);
#ifndef EXTENDED_COLOURS_PALANIM
 #ifndef EXTENDED_BG_COLOURS
	a &= 0x0F;
 #else
	a &= 0x1F;
 #endif
#else
 #ifndef EXTENDED_BG_COLOURS
	a &= 0x1F;
 #else
	a &= 0x3F;
 #endif
#endif

	/* Calculate tile index from character code */
	tile_idx = (int)(c - MAX_FONT_CHAR - 1);
	if (tile_idx < 0) return 1;

	/* Source rect in tileset */
	src.x = (tile_idx % gfx_tiles_per_row) * gfx_tile_wid;
	src.y = (tile_idx / gfx_tiles_per_row) * gfx_tile_hgt;
	src.w = gfx_tile_wid;
	src.h = gfx_tile_hgt;

	/* Dest rect on screen (scaled to font cell size) */
	dst.x = x * td->font_wid;
	dst.y = y * td->font_hgt;
	dst.w = td->font_wid;
	dst.h = td->font_hgt;

	/* Draw to backbuffer */
	SDL_SetRenderTarget(td->renderer, td->backbuf);

	/* Clear destination to black */
	SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
	SDL_RenderFillRect(td->renderer, &dst);

	/* Blit main tileset (actual artwork pixels) */
	SDL_RenderCopy(td->renderer, td->gfx_main, &src, &dst);

	/* Blit FG mask with attribute color */
	SDL_SetTextureColorMod(td->gfx_fg,
	    sdl_colors[a].r, sdl_colors[a].g, sdl_colors[a].b);
	SDL_RenderCopy(td->renderer, td->gfx_fg, &src, &dst);

	return 0;
}

#endif /* USE_GRAPHICS */


/* -------------------------------------------------------------------- */
/*  Glyph cache                                                          */
/* -------------------------------------------------------------------- */

/*
 * Build the glyph cache for a single term_data.
 * Pre-renders each printable ASCII char in each color as an SDL_Texture.
 */
static void build_glyph_cache(term_data *td)
{
	int ci, gi;
	char buf[2];

	/* Free old cache */
	if (td->glyph_cache_valid) {
		for (ci = 0; ci < 256; ci++) {
			for (gi = 0; gi < GLYPH_COUNT; gi++) {
				if (td->glyph_cache[ci][gi]) {
					SDL_DestroyTexture(td->glyph_cache[ci][gi]);
					td->glyph_cache[ci][gi] = NULL;
				}
			}
		}
	}

	if (!td->renderer || !td->font) return;

	buf[1] = '\0';

	/* Only build cache for colors that are actually non-black.
	 * Build all 256 to be safe - the game uses extended palettes. */
	for (ci = 0; ci < 256; ci++) {
		SDL_Color color = sdl_colors[ci];
		/* Skip fully black colors (nothing to render) except index 0 */
		for (gi = 0; gi < GLYPH_COUNT; gi++) {
			buf[0] = (char)(GLYPH_FIRST + gi);
			SDL_Surface *surface = TTF_RenderText_Blended(td->font, buf, color);
			if (surface) {
				td->glyph_cache[ci][gi] = SDL_CreateTextureFromSurface(td->renderer, surface);
				SDL_FreeSurface(surface);
			} else {
				td->glyph_cache[ci][gi] = NULL;
			}
		}
	}

	td->glyph_cache_valid = TRUE;
}

/*
 * Free the glyph cache for a term_data.
 */
static void free_glyph_cache(term_data *td)
{
	int ci, gi;
	if (!td->glyph_cache_valid) return;
	for (ci = 0; ci < 256; ci++) {
		for (gi = 0; gi < GLYPH_COUNT; gi++) {
			if (td->glyph_cache[ci][gi]) {
				SDL_DestroyTexture(td->glyph_cache[ci][gi]);
				td->glyph_cache[ci][gi] = NULL;
			}
		}
	}
	td->glyph_cache_valid = FALSE;
}


/* -------------------------------------------------------------------- */
/*  Term hooks                                                           */
/* -------------------------------------------------------------------- */

/*
 * Hook for "Term_init"
 */
static void Term_init_sdl(term *t)
{
	/* Nothing needed - windows already created in init_sdl() */
}

/*
 * Hook for "Term_nuke"
 */
static void Term_nuke_sdl(term *t)
{
	term_data *td = (term_data *)(t->data);

	free_glyph_cache(td);
#ifdef USE_GRAPHICS
	if (td->gfx_main) { SDL_DestroyTexture(td->gfx_main); td->gfx_main = NULL; }
	if (td->gfx_fg)   { SDL_DestroyTexture(td->gfx_fg);   td->gfx_fg = NULL; }
#endif
	if (td->backbuf)  { SDL_DestroyTexture(td->backbuf);   td->backbuf = NULL; }
	if (td->renderer) { SDL_DestroyRenderer(td->renderer); td->renderer = NULL; }
	if (td->window)   { SDL_DestroyWindow(td->window);     td->window = NULL; }
	if (td->font)     { TTF_CloseFont(td->font);           td->font = NULL; }
}

/*
 * Hook for "Term_wipe" - erase n characters starting at (x,y)
 */
static errr Term_wipe_sdl(int x, int y, int n)
{
	term_data *td = (term_data *)(Term->data);
	SDL_Rect rect;

	rect.x = x * td->font_wid;
	rect.y = y * td->font_hgt;
	rect.w = n * td->font_wid;
	rect.h = td->font_hgt;

	SDL_SetRenderTarget(td->renderer, td->backbuf);
	SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
	SDL_RenderFillRect(td->renderer, &rect);

	return 0;
}

/*
 * Hook for "Term_curs" - draw cursor at (x,y)
 */
static errr Term_curs_sdl(int x, int y)
{
	term_data *td = (term_data *)(Term->data);
	SDL_Rect rect;

	rect.x = x * td->font_wid;
	rect.y = y * td->font_hgt;
	rect.w = td->font_wid;
	rect.h = td->font_hgt;

	SDL_SetRenderTarget(td->renderer, td->backbuf);
	SDL_SetRenderDrawColor(td->renderer, 255, 255, 0, 255);
	SDL_RenderDrawRect(td->renderer, &rect);

	return 0;
}

/*
 * Hook for "Term_text" - draw n characters of color a at (x,y)
 *
 * Uses the glyph cache for performance: blits pre-rendered textures
 * instead of calling TTF_RenderText per call.
 */
static errr Term_text_sdl(int x, int y, int n, byte a, cptr s)
{
	term_data *td = (term_data *)(Term->data);
	int i;
	SDL_Rect dst;

	if (n <= 0) return 0;

	/* Resolve animated/extended colours (same as X11 backend) */
	a = term2attr(a);

	/* Mask to valid colour index (matches X11 backend's ifdef logic) */
#ifndef EXTENDED_COLOURS_PALANIM
 #ifndef EXTENDED_BG_COLOURS
	a &= 0x0F;
 #else
	a &= 0x1F;
 #endif
#else
 #ifndef EXTENDED_BG_COLOURS
	a &= 0x1F;
 #else
	a &= 0x3F;
 #endif
#endif

	/* Wipe the area first */
	Term_wipe_sdl(x, y, n);

	dst.y = y * td->font_hgt;
	dst.w = td->font_wid;
	dst.h = td->font_hgt;

	for (i = 0; i < n; i++) {
		unsigned char ch = (unsigned char)s[i];
		int gi = (int)ch - GLYPH_FIRST;

		dst.x = (x + i) * td->font_wid;

		/* Use glyph cache if character is in cached range */
		if (gi >= 0 && gi < GLYPH_COUNT && td->glyph_cache_valid) {
			SDL_Texture *tex = td->glyph_cache[a][gi];
			if (tex) {
				SDL_RenderCopy(td->renderer, tex, NULL, &dst);
			}
		} else if (ch > 0 && ch < GLYPH_FIRST) {
			/* Control characters (1-31): draw a solid filled block.
			 * Used for FONT_MAP_SOLID_X11 (2), FONT_MAP_VEIN (1), etc. */
			SDL_SetRenderDrawColor(td->renderer,
			    sdl_colors[a].r, sdl_colors[a].g, sdl_colors[a].b, 255);
			SDL_RenderFillRect(td->renderer, &dst);
		}
		/* ch == 0: skip (null char, nothing to draw) */
	}

	return 0;
}


/* -------------------------------------------------------------------- */
/*  Keyboard input processing                                            */
/* -------------------------------------------------------------------- */

/*
 * Process an SDL keyboard event, mimicking the X11 backend's react_keypress().
 *
 * Normal ASCII keys are handled via SDL_TEXTINPUT events.
 * Special keys (arrows, F-keys, numpad, etc.) are encoded as:
 *   \x1F [N][S][O] _ HEXKEYSYM \r
 * and fed to Term_keypress() one byte at a time.
 */
static void handle_sdl_keypress(SDL_KeyboardEvent *ev)
{
	SDL_Keycode key = ev->keysym.sym;
	Uint16 mod = ev->keysym.mod;
	int mc, ms, mo;
	unsigned long ks;
	char msg[128];
	int i;

	SDL_Scancode sc = ev->keysym.scancode;

	/* Ignore modifier-only keys */
	if (is_modifier_key(key)) return;

	/* Reset suppress flag at the start of each new key event.
	 * Keys that don't produce SDL_TEXTINPUT (Escape, Enter, arrows, F-keys)
	 * would otherwise leave this flag stuck TRUE, eating the next key's text. */
	suppress_text_input = FALSE;

	/* Numpad keys: always send digit regardless of NumLock state.
	 * When NumLock is off, SDL translates KP_1 → SDLK_END etc.,
	 * but the scancode still reports the physical numpad key. */
	if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) {
		suppress_text_input = TRUE;
		Term_keypress('1' + (sc - SDL_SCANCODE_KP_1));
		return;
	}
	if (sc == SDL_SCANCODE_KP_0) {
		suppress_text_input = TRUE;
		Term_keypress('0');
		return;
	}

	/* Extract modifier flags */
	mc = (mod & KMOD_CTRL)  ? TRUE : FALSE;
	ms = (mod & KMOD_SHIFT) ? TRUE : FALSE;
	mo = (mod & KMOD_ALT)   ? TRUE : FALSE;

#ifdef ENABLE_SHIFT_SPECIALKEYS
	/* Set shift-special flags (like X11 backend) */
	if (ms) inkey_shift_special |= 0x1;
	if (mc) inkey_shift_special |= 0x2;
	if (mo) inkey_shift_special |= 0x4;
#endif

	/* Handle standard keys that get sent as direct characters */
	switch (key) {
	case SDLK_ESCAPE:
		suppress_text_input = TRUE;
		Term_keypress(ESCAPE);
		return;
	case SDLK_RETURN:
		suppress_text_input = TRUE;
		Term_keypress('\r');
		return;
	case SDLK_TAB:
		suppress_text_input = TRUE;
		Term_keypress('\t');
		return;
	case SDLK_BACKSPACE:
		suppress_text_input = TRUE;
		Term_keypress('\010');
		return;
	case SDLK_DELETE:
		suppress_text_input = TRUE;
		Term_keypress('\010');
		return;
	case SDLK_KP_ENTER:
		suppress_text_input = TRUE;
		Term_keypress('\r');
		return;

	default:
		break;
	}

	/* Get X11 keysym for this key */
	ks = sdl_to_x11_keysym(key);

	/* If it's a special key (has X11 keysym mapping), encode it */
	if (ks) {
		suppress_text_input = TRUE;

		sprintf(msg, "%c%s%s%s_%lX%c", 31,
		        mc ? "N" : "", ms ? "S" : "",
		        mo ? "O" : "",
		        ks, 13);

		for (i = 0; msg[i]; i++)
			Term_keypress(msg[i]);
		return;
	}

	/* Ctrl+letter: send as control character directly */
	if (mc && !mo && key >= SDLK_a && key <= SDLK_z) {
		suppress_text_input = TRUE;
		Term_keypress((int)(key - SDLK_a + 1));
		return;
	}

	/* Alt+key: encode with O modifier using the key as keysym */
	if (mo && key < 0x100) {
		suppress_text_input = TRUE;
		sprintf(msg, "%c%s%sO_%lX%c", 31,
		        mc ? "N" : "", ms ? "S" : "",
		        (unsigned long)key, 13);
		for (i = 0; msg[i]; i++)
			Term_keypress(msg[i]);
		return;
	}

	/* Normal printable keys: let SDL_TEXTINPUT handle them */
	/* (suppress_text_input stays FALSE) */
}

/*
 * Handle an SDL_TEXTINPUT event.
 * This fires for normal character input (after KEYDOWN).
 */
static void handle_sdl_textinput(SDL_TextInputEvent *ev)
{
	int i;

	if (suppress_text_input) {
		suppress_text_input = FALSE;
		return;
	}

	/* Send each byte as a keypress */
	for (i = 0; ev->text[i]; i++) {
		Term_keypress((unsigned char)ev->text[i]);
	}
}


/* -------------------------------------------------------------------- */
/*  Event processing                                                     */
/* -------------------------------------------------------------------- */

/*
 * Process SDL events.
 *
 * If wait is TRUE, block until at least one event arrives.
 * If wait is FALSE, process any pending events without blocking.
 *
 * Returns 0 if events were processed, 1 if no events.
 */
static errr CheckEvent_sdl(bool wait)
{
	SDL_Event event;
	bool got_event = FALSE;
	term *old_term = Term;

	if (wait) {
		/* Block until an event arrives */
		if (!SDL_WaitEvent(&event)) return 1;
		/* Push it back so the poll loop below processes it */
		SDL_PushEvent(&event);
	}

	/* Process all pending events */
	while (SDL_PollEvent(&event)) {
		got_event = TRUE;

		switch (event.type) {

		case SDL_QUIT:
			/* Clean shutdown */
			quit(NULL);
			break;

		case SDL_KEYDOWN:
		{
			term_data *td;

			/* Find which window has focus */
			td = term_data_from_window_id(event.key.windowID);
			if (!td) break;

			/* Activate the main term for keyboard input
			 * (all keyboard input goes to main term, like X11) */
			Term_activate(&data[0].t);

			handle_sdl_keypress(&event.key);
			break;
		}

		case SDL_TEXTINPUT:
		{
			/* Text input always goes to main term */
			Term_activate(&data[0].t);
			handle_sdl_textinput(&event.text);
			break;
		}

		case SDL_WINDOWEVENT:
		{
			term_data *td = term_data_from_window_id(event.window.windowID);
			if (!td) break;

			switch (event.window.event) {

			case SDL_WINDOWEVENT_EXPOSED:
				/* Redraw the exposed window */
				Term_activate(&td->t);
				Term_redraw();
				break;

			case SDL_WINDOWEVENT_SIZE_CHANGED:
			{
				/* Window was resized - recalculate grid dimensions */
				int new_w = event.window.data1;
				int new_h = event.window.data2;
				int new_cols = new_w / td->font_wid;
				int new_rows = new_h / td->font_hgt;

				if (new_cols < 1) new_cols = 1;
				if (new_rows < 1) new_rows = 1;

				/* Main window: enforce minimum 80x24 */
				if (term_data_index(td) == 0) {
					if (new_cols < 80) new_cols = 80;
					if (new_rows < 24) new_rows = 24;
				}

				if (new_cols != td->cols || new_rows != td->rows) {
					td->cols = new_cols;
					td->rows = new_rows;

					/* Recreate backbuffer at new size */
					if (td->backbuf) SDL_DestroyTexture(td->backbuf);
					td->backbuf = SDL_CreateTexture(td->renderer,
					    SDL_PIXELFORMAT_RGBA8888,
					    SDL_TEXTUREACCESS_TARGET,
					    new_w, new_h);
					if (td->backbuf) {
						SDL_SetRenderTarget(td->renderer, td->backbuf);
						SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
						SDL_RenderClear(td->renderer);
						SDL_SetRenderTarget(td->renderer, NULL);
					}

					Term_activate(&td->t);
					Term_resize(td->cols, td->rows);

					/* Update screen_wid/screen_hgt for main window */
					if (term_data_index(td) == 0) {
						screen_wid = td->cols - SCREEN_PAD_X;
						screen_hgt = td->rows - SCREEN_PAD_Y;
					}
				}
				break;
			}

			case SDL_WINDOWEVENT_CLOSE:
			{
				int idx = term_data_index(td);
				if (idx == 0) {
					/* Main window close = quit */
					quit(NULL);
				} else {
					/* Hide sub-window */
					SDL_HideWindow(td->window);
					td->t.mapped_flag = FALSE;
				}
				break;
			}

			case SDL_WINDOWEVENT_FOCUS_GAINED:
				/* Track focus but don't change active term
				 * (keyboard always goes to main) */
				break;
			}
			break;
		}

		default:
			break;
		}
	}

	/* Restore previous term */
	if (old_term) Term_activate(old_term);

	return got_event ? 0 : 1;
}


/* -------------------------------------------------------------------- */
/*  Term_xtra hook                                                       */
/* -------------------------------------------------------------------- */

/*
 * Hook for "Term_xtra" - handle all extra term operations
 */
static errr Term_xtra_sdl(int n, int v)
{
	switch (n) {
	case TERM_XTRA_EVENT:
		return CheckEvent_sdl(v);

	case TERM_XTRA_FLUSH:
		while (!CheckEvent_sdl(FALSE))
			;
		return 0;

	case TERM_XTRA_CLEAR:
	{
		term_data *td = (term_data *)(Term->data);
		SDL_SetRenderTarget(td->renderer, td->backbuf);
		SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
		SDL_RenderClear(td->renderer);
		return 0;
	}

	case TERM_XTRA_FRESH:
	{
		term_data *td = (term_data *)(Term->data);
		/* Copy backbuffer to screen and present */
		SDL_SetRenderTarget(td->renderer, NULL);
		SDL_RenderCopy(td->renderer, td->backbuf, NULL, NULL);
		SDL_RenderPresent(td->renderer);
		return 0;
	}

	case TERM_XTRA_NOISE:
		/* System beep - SDL doesn't have a built-in beep, ignore */
		return 0;

	case TERM_XTRA_BORED:
		return CheckEvent_sdl(FALSE);

	case TERM_XTRA_LEVEL:
	{
		term_data *td = (term_data *)(Term->data);
		if (v) {
			/* Activate: set this as the active drawing target */
			active_td = td;
		}
		return 0;
	}

	case TERM_XTRA_SHAPE:
		/* Cursor shape - we always draw a software cursor, ignore */
		return 0;

	case TERM_XTRA_REACT:
	{
		int i;
		/* Colors may have changed - rebuild color table and glyph caches */
		init_colors();
		for (i = 0; i < ANGBAND_TERM_MAX; i++) {
			if (data[i].window && data[i].glyph_cache_valid) {
				build_glyph_cache(&data[i]);
			}
		}
		return 0;
	}

	case TERM_XTRA_DELAY:
		if (v > 0) SDL_Delay(v);
		return 0;

	case TERM_XTRA_ALIVE:
		return 0;
	}

	/* Unknown action */
	return 1;
}


/* -------------------------------------------------------------------- */
/*  Window resizing                                                      */
/* -------------------------------------------------------------------- */

/*
 * Resize a single term window to new character dimensions.
 */
static void resize_sdl_term(int term_idx, int cols, int rows)
{
	term_data *td = &data[term_idx];
	term *old_term = Term;
	int w, h;

	if (!td->window) return;

	/* Enforce minimums for main window */
	if (term_idx == 0) {
		if (cols < 80) cols = 80;
		if (rows < 24) rows = 24;
	}
	if (cols < 1) cols = 1;
	if (rows < 1) rows = 1;

	/* No change needed? */
	if (cols == td->cols && rows == td->rows) return;

	/* Calculate pixel dimensions */
	w = cols * td->font_wid;
	h = rows * td->font_hgt;

	/* Resize SDL window */
	SDL_SetWindowSize(td->window, w, h);

	/* Recreate backbuffer at new size */
	if (td->backbuf) SDL_DestroyTexture(td->backbuf);
	td->backbuf = SDL_CreateTexture(td->renderer,
	    SDL_PIXELFORMAT_RGBA8888,
	    SDL_TEXTUREACCESS_TARGET,
	    w, h);
	if (td->backbuf) {
		SDL_SetRenderTarget(td->renderer, td->backbuf);
		SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
		SDL_RenderClear(td->renderer);
		SDL_SetRenderTarget(td->renderer, NULL);
	}

	/* Update term dimensions */
	td->cols = cols;
	td->rows = rows;

	/* Resize the term structure */
	Term_activate(&td->t);
	Term_resize(cols, rows);

	/* Restore previous term */
	if (old_term) Term_activate(old_term);
}

/*
 * Resize the main window to given character dimensions.
 * Called via the resize_main_window function pointer.
 */
void resize_main_window_sdl(int cols, int rows)
{
	int new_screen_wid, new_screen_hgt;

	resize_sdl_term(0, cols, rows);

	/* Update screen globals for main window */
	new_screen_wid = cols - SCREEN_PAD_X;
	new_screen_hgt = rows - SCREEN_PAD_Y;

	/* Snap screen_hgt to valid values (SCREEN_HGT or MAX_SCREEN_HGT) */
	if (new_screen_hgt <= SCREEN_HGT)
		new_screen_hgt = SCREEN_HGT;
	else
		new_screen_hgt = MAX_SCREEN_HGT;

	if (screen_wid != new_screen_wid || screen_hgt != new_screen_hgt) {
		screen_wid = new_screen_wid;
		screen_hgt = new_screen_hgt;

#ifdef GLOBAL_BIG_MAP
		if (global_c_cfg_big_map && rows == DEFAULT_TERM_HGT)
			global_c_cfg_big_map = FALSE;
		else if (!global_c_cfg_big_map && rows != DEFAULT_TERM_HGT)
			global_c_cfg_big_map = TRUE;
#endif

		if (in_game) Send_screen_dimensions();
	}

	if (in_game) cmd_redraw();
}


/* -------------------------------------------------------------------- */
/*  Window initialization helper                                         */
/* -------------------------------------------------------------------- */

/*
 * Initialize a single term_data / term window.
 *
 * idx: window index (0 = main, 1-9 = sub-windows)
 * Returns 0 on success, -1 on failure.
 */
static int sdl_term_init(int idx)
{
	term_data *td = &data[idx];
	term *t = &td->t;
	int x, y, w, h;
	Uint32 flags;

	int pt_size;

	/* Set dimensions from term_prefs or defaults */
	td->cols = term_prefs[idx].columns;
	td->rows = term_prefs[idx].lines;
	if (td->cols < 1) td->cols = DEFAULT_TERM_WID;
	if (td->rows < 1) td->rows = DEFAULT_TERM_HGT;

	/* Main window minimum */
	if (idx == 0) {
		if (td->cols < 80) td->cols = 80;
		if (td->rows < 24) td->rows = 24;
	}

	/* Per-window font: parse height from term_prefs font spec (e.g. "10x20" → 20) */
	pt_size = sdl_default_pt_size;
	if (term_prefs[idx].font[0]) {
		char *xp = strchr(term_prefs[idx].font, 'x');
		if (xp && xp[1]) {
			int h = atoi(xp + 1);
			if (h >= 8 && h <= 72) pt_size = h;
		}
	}

	td->font = TTF_OpenFont(sdl_font_path, pt_size);
	if (!td->font) {
		fprintf(stderr, "SDL: Failed to open font at size %d for window %d: %s\n",
		        pt_size, idx, TTF_GetError());
		return -1;
	}
	TTF_SizeText(td->font, "W", &td->font_wid, &td->font_hgt);

	/* Window title */
	if (idx == 0) {
		td->title = "TomeNET";
	} else {
		td->title = ang_term_name[idx];
	}

	/* Window position */
	x = term_prefs[idx].x ? term_prefs[idx].x : SDL_WINDOWPOS_UNDEFINED;
	y = term_prefs[idx].y ? term_prefs[idx].y : SDL_WINDOWPOS_UNDEFINED;

	/* Pixel dimensions */
	w = td->cols * td->font_wid;
	h = td->rows * td->font_hgt;

	/* Window flags */
	flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
	if (idx == 0) {
		flags |= SDL_WINDOW_INPUT_FOCUS;
	}

	/* Create window */
	td->window = SDL_CreateWindow(td->title, x, y, w, h, flags);
	if (!td->window) {
		fprintf(stderr, "SDL: Failed to create window %d: %s\n", idx, SDL_GetError());
		return -1;
	}
	td->window_id = SDL_GetWindowID(td->window);

	/* Create renderer */
	td->renderer = SDL_CreateRenderer(td->window, -1,
	                                  SDL_RENDERER_ACCELERATED);
	if (!td->renderer) {
		/* Fallback to software renderer */
		td->renderer = SDL_CreateRenderer(td->window, -1, SDL_RENDERER_SOFTWARE);
	}
	if (!td->renderer) {
		fprintf(stderr, "SDL: Failed to create renderer %d: %s\n", idx, SDL_GetError());
		SDL_DestroyWindow(td->window);
		td->window = NULL;
		return -1;
	}

	/* Create persistent back-buffer texture (render target) */
	td->backbuf = SDL_CreateTexture(td->renderer,
	                                SDL_PIXELFORMAT_RGBA8888,
	                                SDL_TEXTUREACCESS_TARGET,
	                                w, h);
	if (!td->backbuf) {
		fprintf(stderr, "SDL: Failed to create backbuffer %d: %s\n", idx, SDL_GetError());
		SDL_DestroyRenderer(td->renderer);
		SDL_DestroyWindow(td->window);
		td->renderer = NULL;
		td->window = NULL;
		return -1;
	}

	/* Clear backbuffer to black */
	SDL_SetRenderTarget(td->renderer, td->backbuf);
	SDL_SetRenderDrawColor(td->renderer, 0, 0, 0, 255);
	SDL_RenderClear(td->renderer);
	SDL_SetRenderTarget(td->renderer, NULL);

	/* Build glyph cache */
	td->glyph_cache_valid = FALSE;
	build_glyph_cache(td);

	/* Initialize the term structure */
	term_init(t, td->cols, td->rows, (idx == 0) ? 1024 : 16);
	t->data = td;
	t->soft_cursor = TRUE;
	t->attr_blank = TERM_WHITE;
	t->char_blank = ' ';

	/* Set hooks */
	t->init_hook = Term_init_sdl;
	t->nuke_hook = Term_nuke_sdl;
	t->xtra_hook = Term_xtra_sdl;
	t->curs_hook = Term_curs_sdl;
	t->wipe_hook = Term_wipe_sdl;
	t->text_hook = Term_text_sdl;

#ifdef USE_GRAPHICS
	/* Set up graphics hooks if tileset was loaded */
	if (use_graphics && gfx_surface_main && gfx_surface_fg) {
		if (sdl_create_gfx_textures(td) == 0) {
			t->pict_hook = Term_pict_sdl;
			t->higher_pict = TRUE;
		} else {
			fprintf(stderr, "SDL: Couldn't create graphics textures for terminal %d\n", idx);
		}
	}
#endif

	/* Register in the global term array */
	ang_term[idx] = t;

	return 0;
}


/* -------------------------------------------------------------------- */
/*  Config / prefs sync                                                  */
/* -------------------------------------------------------------------- */

/* term_get_visibility() is provided by main-gcu.c (always compiled in) */

/*
 * Update term_prefs[] from current SDL window state (position, size).
 * Called before saving config to .tomenetrc.
 */
void all_term_data_to_term_prefs(void)
{
	int i, wx, wy;

	for (i = 0; i < ANGBAND_TERM_MAX; i++) {
		term_data *td = &data[i];
		if (!td->window) continue;

		SDL_GetWindowPosition(td->window, &wx, &wy);
		term_prefs[i].x = wx;
		term_prefs[i].y = wy;
		term_prefs[i].columns = td->cols;
		term_prefs[i].lines = td->rows;
		term_prefs[i].visible = (i == 0) ? TRUE : td->t.mapped_flag;
	}
}


/* -------------------------------------------------------------------- */
/*  Main initialization entry point                                      */
/* -------------------------------------------------------------------- */

/*
 * Initialize the SDL2 display backend.
 *
 * Called from client.c main() when USE_SDL is defined.
 * Returns 0 on success, non-zero on failure.
 */
errr init_sdl(void)
{
	int i;
	const char *font_env;
	const char *font_size_env;
	TTF_Font *test_font = NULL;

	/* Candidate font paths to try */
	static const char *font_candidates[] = {
		"/System/Library/Fonts/Menlo.ttc",
		"/System/Library/Fonts/Monaco.ttf",
		"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
		"/usr/share/fonts/TTF/DejaVuSansMono.ttf",
		NULL
	};

	/* Environment variable overrides for default font size */
	font_size_env = getenv("TOMENET_SDL_FONT_SIZE");
	if (font_size_env) {
		int sz = atoi(font_size_env);
		if (sz >= 8 && sz <= 72) sdl_default_pt_size = sz;
	}

	/* Initialize SDL video subsystem */
	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
		return -1;
	}

	/* Initialize SDL_ttf */
	if (TTF_Init() == -1) {
		fprintf(stderr, "TTF_Init failed: %s\n", TTF_GetError());
		SDL_Quit();
		return -1;
	}

	/* Find a usable font file and store the path */
	sdl_font_path[0] = '\0';
	font_env = getenv("TOMENET_SDL_FONT");
	if (font_env) {
		test_font = TTF_OpenFont(font_env, 12);
		if (test_font) {
			strncpy(sdl_font_path, font_env, sizeof(sdl_font_path) - 1);
			TTF_CloseFont(test_font);
		}
	}
	if (!sdl_font_path[0]) {
		for (i = 0; font_candidates[i]; i++) {
			test_font = TTF_OpenFont(font_candidates[i], 12);
			if (test_font) {
				strncpy(sdl_font_path, font_candidates[i], sizeof(sdl_font_path) - 1);
				TTF_CloseFont(test_font);
				break;
			}
		}
	}
	if (!sdl_font_path[0]) {
		fprintf(stderr, "SDL: Failed to find any font: %s\n", TTF_GetError());
		fprintf(stderr, "Set TOMENET_SDL_FONT environment variable to a TTF font path.\n");
		TTF_Quit();
		SDL_Quit();
		return -1;
	}

	/* Initialize color table */
	init_colors();

#ifdef USE_GRAPHICS
	/* Load graphical tileset if requested */
	if (use_graphics) {
		if (init_graphics_sdl() != 0) {
			fprintf(stderr, "SDL: Graphics initialization failed, falling back to text mode.\n");
			/* init_graphics_sdl already set use_graphics = 0 */
		}
	}
#endif

	/* Clear all term_data entries */
	memset(data, 0, sizeof(data));

	/* Initialize the main window (always) */
	if (sdl_term_init(0) != 0) {
		fprintf(stderr, "SDL: Failed to initialize main window\n");
		TTF_Quit();
		SDL_Quit();
		return -1;
	}

	/* Initialize sub-windows if configured as visible */
	for (i = 1; i < ANGBAND_TERM_MAX; i++) {
		if (term_prefs[i].visible) {
			if (sdl_term_init(i) != 0) {
				fprintf(stderr, "SDL: Failed to initialize sub-window %d\n", i);
				/* Non-fatal - continue without this sub-window */
			}
		}
	}

	/* Activate the main term */
	Term_activate(&data[0].t);
	active_td = &data[0];

	/* Set OS-specific resize_main_window() hook */
	resize_main_window = resize_main_window_sdl;

	/* Enable SDL text input (generates SDL_TEXTINPUT events) */
	SDL_StartTextInput();

	return 0;
}

#endif /* USE_SDL */
