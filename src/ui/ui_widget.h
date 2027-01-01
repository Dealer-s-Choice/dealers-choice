#ifndef __UI_WIDGET_H
#define __UI_WIDGET_H

#include "graphics.h"
#include <stdbool.h>

#define MAX_WIDGETS 128

typedef struct UIWidget_t UIWidget_t;

struct UIWidget_t {
  SDL_Rect rect;
  bool hovered;
  bool enabled;
  bool selected;

  void (*render)(UIWidget_t *w);
  void (*destroy)(UIWidget_t *w);
};

#define UI_TABLE_MAX_ROWS 32
#define UI_TABLE_MAX_COLS 8

typedef struct {
  int x;
  int y;

  int rows;
  int cols;

  int row_spacing;
  int col_spacing;

  int col_width[UI_TABLE_MAX_COLS];
  int col_align[UI_TABLE_MAX_COLS]; // 0 = center (default), 1 = left
  int row_height[UI_TABLE_MAX_ROWS];

  UIWidget_t *cells[UI_TABLE_MAX_ROWS][UI_TABLE_MAX_COLS];

  bool dirty;
} UITable_t;

typedef struct {
  UIWidget_t *items[MAX_WIDGETS];
  int count;
} UIRegistry_t;

/* lifecycle helpers */
void ui_widget_render(UIWidget_t *w);
void ui_widget_destroy(UIWidget_t *w);

/* simple layout helper */
void ui_widget_place(UIWidget_t *w, int x, int y);

void ui_table_begin(UITable_t *t, int x, int y, int cols);

void ui_table_add(UITable_t *t, int row, int col, UIWidget_t *w);

void ui_table_layout(UITable_t *t);

void ui_table_draw_row_separators(const UITable_t *t, SDL_Renderer *renderer);

/* Draw a styled backdrop for a laid-out table: a translucent panel, a darker
 * header band, faint zebra striping, a header underline, and a border. Call
 * before rendering the cells so the text/buttons land on top. Used by the
 * connect-screen server list and the lobby player list. */
void ui_table_draw_styled_backdrop(const UITable_t *t, SDL_Renderer *r);

void ui_register(UIRegistry_t *reg, UIWidget_t *w);

void ui_unregister(UIRegistry_t *reg, UIWidget_t *w);

/* Unregister and destroy a widget, then clear the pointer to it. Does nothing if
 * the pointer is NULL. A macro because every widget type has its own pointer type;
 * widget is evaluated more than once. */
#define UI_REMOVE(reg, widget)                                                                     \
  do {                                                                                             \
    if (widget) {                                                                                  \
      ui_unregister((reg), &(widget)->base);                                                       \
      ui_widget_destroy(&(widget)->base);                                                          \
      (widget) = NULL;                                                                             \
    }                                                                                              \
  } while (0)

void ui_destroy_all(UIRegistry_t *reg);

void ui_render_all(UIRegistry_t *reg);
#endif
