#ifndef NEBULA_DOM_H
#define NEBULA_DOM_H
/* Parses a page into a tree and prints it, one line per node. 0 ok, -1 failed. */
int dom_dump(const char *html, unsigned long len, void (*print)(const char *line));
/* textContent of the element with this id: its length, or -1 */
int dom_text_get(const char *html, unsigned long len, const char *id, char *to, int max);
/* sets it and writes the whole page back into `to`: its length, or -1 */
int dom_text_set(const char *html, unsigned long len, const char *id,
                 const char *text, unsigned long n, char *to, int max);

#endif
