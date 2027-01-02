#ifndef NEBULA_DOM_H
#define NEBULA_DOM_H
/* Parses a page into a tree and prints it, one line per node. 0 ok, -1 failed. */
int dom_dump(const char *html, unsigned long len, void (*print)(const char *line));
#endif
