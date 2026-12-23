#ifndef NEBULA_DOC_VIEWER_H
#define NEBULA_DOC_VIEWER_H

#include "../../include/types.h"

/* Full-screen read-only text viewer. path == 0 shows the help page. */
int  doc_viewer_open(const char *path);   /* 0 on success */
int  doc_viewer_is_open(void);
void doc_viewer_draw(void);
void doc_viewer_handle_key(char key);
void doc_viewer_handle_click(uint32_t x, uint32_t y);

#endif
