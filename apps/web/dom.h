#ifndef NEBULA_DOM_H
#define NEBULA_DOM_H
/* Parses a page into a tree and prints it, one line per node. 0 ok, -1 failed. */
int dom_dump(const char *html, unsigned long len, void (*print)(const char *line));
/* textContent of the element with this id: its length, or -1 */
int dom_text_get(const char *html, unsigned long len, unsigned long version,
                 const char *id, char *to, int max);
/* sets it and writes the whole page back into `to`: its length, or -1 */
int dom_text_set(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *text, unsigned long n, char *to, int max);
int dom_attr_get(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *name, char *to, int max);
int dom_attr_set(const char *html, unsigned long len, unsigned long version,
                 const char *id, const char *name, const char *value,
                 unsigned long n, char *to, int max);
int dom_take(const char *html, unsigned long len, unsigned long version,
             const char *id, char *cut, int cut_max, int *cut_len,
             char *to, int max);
int dom_insert(const char *html, unsigned long len, unsigned long version,
               const char *id, const char *piece, unsigned long n, int where,
               char *to, int max);
int dom_inner_set(const char *html, unsigned long len, unsigned long version,
                  const char *id, const char *piece, unsigned long n,
                  char *to, int max);
/* ids of the matching elements (given one if needed): how many, or -1.
 * If ids were added the new page is in `to` and *new_len is not -1. */
int dom_query(const char *html, unsigned long len, unsigned long version,
              const char *selector, const char *scope, unsigned int *next_id,
              char (*ids)[64], int max, char *to, int to_max, int *new_len);
int dom_attr_remove(const char *html, unsigned long len, unsigned long version,
                    const char *id, const char *name, char *to, int max);
/* frees the tree kept between calls */
void dom_close(void);

#endif
