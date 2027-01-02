#ifndef NEBULA_WEB_H
#define NEBULA_WEB_H

/* Shows a page full screen until q is pressed or a link is chosen with 1-9.
 * Returns 1 and fills `link` (256 bytes) for a link, else 0. */
#include "../../include/image.h"

/* Provided by the shell: downloads and decodes the picture named by an
 * <img src> of the current page. 0 = ok. */
int web_load_image(const char *src, image_t *img);

int web_view(const char *html, const char *url, char *link);

/* fetches a <script src>; its length, or -1. Provided by the shell. */
int web_load_script(const char *src, const char **text);

#endif
