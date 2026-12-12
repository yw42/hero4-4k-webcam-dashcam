// SPDX-License-Identifier: GPL-2.0
#ifndef H4_JSON_H
#define H4_JSON_H
#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define H4_JSON_MAX_TOKENS 2048

struct token { const char *a, *b; int parent; char type; };
struct json { const char *p; struct token t[H4_JSON_MAX_TOKENS]; int n; };
static void ws(struct json *j) { while (isspace((unsigned char)*j->p)) j->p++; }
static int value(struct json *j, int parent, int depth)
{
    ws(j);
    if (depth > 8 || j->n == H4_JSON_MAX_TOKENS || !*j->p) return -1;
    int i = j->n++;
    struct token *t = &j->t[i]; t->a = j->p; t->parent = parent; t->type = *j->p;
    if (*j->p == '{' || *j->p == '[') {
        char end = *j->p++ == '{' ? '}' : ']'; ws(j);
        if (*j->p != end) for (;;) {
            if (end == '}' && *j->p != '"') return -1;
            if (value(j, i, depth + 1) < 0) return -1;
            ws(j);
            if (end == '}') {
                if (*j->p++ != ':') return -1;
                if (value(j, i, depth + 1) < 0) return -1;
                ws(j);
            }
            if (*j->p == end) break;
            if (*j->p++ != ',') return -1;
            ws(j);
        }
        j->p++;
    } else if (*j->p == '"') {
        j->p++;
        while (*j->p && *j->p != '"') {
            if ((unsigned char)*j->p < 32) return -1;
            if (*j->p++ == '\\') {
                if (!*j->p || !strchr("\"\\/bfnrtu", *j->p)) return -1;
                if (*j->p++ == 'u') for (int k = 0; k < 4; k++) {
                    if (!isxdigit((unsigned char)*j->p)) return -1;
                    j->p++;
                }
            }
        }
        if (*j->p++ != '"') return -1;
    } else {
        const char *a = j->p;
        while (*j->p && !strchr(",}] \t\r\n", *j->p)) j->p++;
        size_t n = (size_t)(j->p - a);
        if (!(n == 4 && (!memcmp(a, "true", 4) || !memcmp(a, "null", 4))) &&
            !(n == 5 && !memcmp(a, "false", 5))) {
            const char *p = a;
            if (*p == '-') p++;
            if (p == j->p || !isdigit((unsigned char)*p)) return -1;
            if (*p == '0') p++; else while (p < j->p && isdigit((unsigned char)*p)) p++;
            if (p < j->p && *p == '.') {
                p++; const char *q = p; while (p < j->p && isdigit((unsigned char)*p)) p++;
                if (q == p) return -1;
            }
            if (p < j->p && (*p == 'e' || *p == 'E')) {
                p++; if (p < j->p && (*p == '+' || *p == '-')) p++;
                const char *q = p; while (p < j->p && isdigit((unsigned char)*p)) p++;
                if (q == p) return -1;
            }
            if (p != j->p) return -1;
        }
        t->type = 'v';
    }
    t->b = j->p;
    return i;
}
static int parse(struct json *j, const char *s)
{
    memset(j, 0, sizeof(*j)); j->p = s;
    if (value(j, -1, 0) != 0) return -1;
    ws(j); return *j->p ? -1 : 0;
}
static int member(struct json *j, int object, const char *key)
{
    if (object < 0 || j->t[object].type != '{') return -1;
    int found = -1;
    size_t klen = strlen(key);
    for (int i = object + 1; i < j->n; i++) if (j->t[i].parent == object) {
        struct token *t = &j->t[i];
        if (t->type != '"' || i + 1 == j->n) return -1;
        if (t->b - t->a == (long)(klen + 2) && !memcmp(t->a + 1, key, klen)) {
            if (found >= 0) return -1;
            found = i + 1;
        }
        i++;
        while (i + 1 < j->n && j->t[i + 1].parent != object) i++;
    }
    return found;
}
static int number(struct json *j, int i)
{
    if (i < 0 || j->t[i].type != 'v') return -1;
    const char *p = j->t[i].a, *end = j->t[i].b;
    unsigned n = 0;
    if (p == end) return -1;
    for (; p < end; p++) {
        if (!isdigit((unsigned char)*p) || n > ((unsigned)INT_MAX - (unsigned)(*p - '0')) / 10) return -1;
        n = n * 10 + (unsigned)(*p - '0');
    }
    return (int)n;
}
static int field(struct json *j, int object, const char *key) { return number(j, member(j, object, key)); }

/* Validate GoPro HERO4 v05.00.00 /gp/gpControl HTTP 200 command/setting replies.
 * Disassembly of libgpCtrlD.so (_Z22http_output_empty_json @ 0x24448) and
 * cgi-bin/gpControl confirms:
 *   - /setting/<id>/<val> and /command/<op> return "{}\n" (empty JSON object) on success;
 *   - /execute?* returns {"status":"0"} (string "0") or {"status":0};
 *   - errors include "gperr" or a non-zero "status".
 */
static int command_accepted(struct json *j)
{
    if (j->n < 1 || j->t[0].type != '{') return 0;
    if (member(j, 0, "gperr") >= 0) return 0;
    if (j->n == 1) return 1; /* empty {} */
    int s = member(j, 0, "status");
    if (s < 0) return 0;
    if (number(j, s) == 0) return 1;
    if (j->t[s].type == '"' && j->t[s].b - j->t[s].a == 3 && !memcmp(j->t[s].a, "\"0\"", 3))
        return 1;
    return 0;
}
#endif
