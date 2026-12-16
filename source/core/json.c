#include "json.h"
#include <stdlib.h>
#include <string.h>

typedef struct { const char *p; int err; } parser;

static void skip_ws(parser *s) {
    while (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r') s->p++;
}

static json *new_node(json_type t) {
    json *j = calloc(1, sizeof *j);
    if (j) j->type = t;
    return j;
}

static int hex4(parser *s, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = *s->p++;
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
        else return 0;
    }
    *out = v;
    return 1;
}

static int utf8_encode(unsigned cp, char *b) {
    if (cp < 0x80) { b[0] = cp; return 1; }
    if (cp < 0x800) { b[0] = 0xC0 | (cp >> 6); b[1] = 0x80 | (cp & 0x3F); return 2; }
    if (cp < 0x10000) {
        b[0] = 0xE0 | (cp >> 12); b[1] = 0x80 | ((cp >> 6) & 0x3F); b[2] = 0x80 | (cp & 0x3F);
        return 3;
    }
    b[0] = 0xF0 | (cp >> 18); b[1] = 0x80 | ((cp >> 12) & 0x3F);
    b[2] = 0x80 | ((cp >> 6) & 0x3F); b[3] = 0x80 | (cp & 0x3F);
    return 4;
}

static char *parse_string(parser *s) {
    size_t cap = 32, len = 0;
    char *o = malloc(cap);
    if (!o) { s->err = 1; return NULL; }
    s->p++; /* salta " */
    while (*s->p && *s->p != '"') {
        char buf[4];
        int n = 1;
        char c = *s->p++;
        if (c == '\\') {
            char e = *s->p++;
            switch (e) {
                case 'n': buf[0] = '\n'; break;
                case 'r': buf[0] = '\r'; break;
                case 't': buf[0] = '\t'; break;
                case 'b': buf[0] = '\b'; break;
                case 'f': buf[0] = '\f'; break;
                case '/': buf[0] = '/'; break;
                case '\\': buf[0] = '\\'; break;
                case '"': buf[0] = '"'; break;
                case 'u': {
                    unsigned cp, lo;
                    if (!hex4(s, &cp)) { s->err = 1; break; }
                    if (cp >= 0xD800 && cp <= 0xDBFF && s->p[0] == '\\' && s->p[1] == 'u') {
                        s->p += 2;
                        if (!hex4(s, &lo)) { s->err = 1; break; }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    n = utf8_encode(cp, buf);
                    break;
                }
                default: s->err = 1; break;
            }
            if (s->err) break;
        } else {
            buf[0] = c;
        }
        if (len + n + 1 > cap) {
            while (len + n + 1 > cap) cap *= 2;
            char *nb = realloc(o, cap);
            if (!nb) { s->err = 1; break; }
            o = nb;
        }
        memcpy(o + len, buf, n);
        len += n;
    }
    if (s->err || *s->p != '"') { s->err = 1; free(o); return NULL; }
    s->p++;
    o[len] = 0;
    return o;
}

static json *parse_value(parser *s, int depth);

static json *parse_container(parser *s, int depth, int is_obj) {
    json *j = new_node(is_obj ? JSON_OBJECT : JSON_ARRAY);
    json *tail = NULL;
    char close = is_obj ? '}' : ']';
    if (!j) { s->err = 1; return NULL; }
    s->p++;
    skip_ws(s);
    if (*s->p == close) { s->p++; return j; }
    for (;;) {
        char *key = NULL;
        skip_ws(s);
        if (is_obj) {
            if (*s->p != '"') { s->err = 1; break; }
            key = parse_string(s);
            if (s->err) break;
            skip_ws(s);
            if (*s->p != ':') { free(key); s->err = 1; break; }
            s->p++;
        }
        json *v = parse_value(s, depth + 1);
        if (s->err) { free(key); json_free(v); break; }
        v->key = key;
        if (tail) tail->next = v; else j->child = v;
        tail = v;
        skip_ws(s);
        if (*s->p == ',') { s->p++; continue; }
        if (*s->p == close) { s->p++; break; }
        s->err = 1;
        break;
    }
    if (s->err) { json_free(j); return NULL; }
    return j;
}

static json *parse_value(parser *s, int depth) {
    skip_ws(s);
    if (depth > 64) { s->err = 1; return NULL; }
    switch (*s->p) {
        case '{': return parse_container(s, depth, 1);
        case '[': return parse_container(s, depth, 0);
        case '"': {
            json *j = new_node(JSON_STRING);
            if (!j) { s->err = 1; return NULL; }
            j->str = parse_string(s);
            if (s->err) { free(j); return NULL; }
            return j;
        }
        case 't':
            if (!strncmp(s->p, "true", 4)) { s->p += 4; json *j = new_node(JSON_BOOL); if (j) j->num = 1; else s->err = 1; return j; }
            break;
        case 'f':
            if (!strncmp(s->p, "false", 5)) { s->p += 5; json *j = new_node(JSON_BOOL); if (!j) s->err = 1; return j; }
            break;
        case 'n':
            if (!strncmp(s->p, "null", 4)) { s->p += 4; json *j = new_node(JSON_NULL); if (!j) s->err = 1; return j; }
            break;
        default: {
            char *end;
            double d = strtod(s->p, &end);
            if (end == s->p) break;
            s->p = end;
            json *j = new_node(JSON_NUMBER);
            if (j) j->num = d; else s->err = 1;
            return j;
        }
    }
    s->err = 1;
    return NULL;
}

json *json_parse(const char *text) {
    if (!text) return NULL;
    parser s = { text, 0 };
    json *j = parse_value(&s, 0);
    if (s.err) { json_free(j); return NULL; }
    return j;
}

void json_free(json *j) {
    while (j) {
        json *next = j->next;
        json_free(j->child);
        free(j->key);
        free(j->str);
        free(j);
        j = next;
    }
}

json *json_get(const json *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJECT) return NULL;
    for (json *c = obj->child; c; c = c->next)
        if (c->key && !strcmp(c->key, key)) return c;
    return NULL;
}

const char *json_str(const json *obj, const char *key) {
    json *v = json_get(obj, key);
    return (v && v->type == JSON_STRING) ? v->str : "";
}

double json_num(const json *obj, const char *key) {
    json *v = json_get(obj, key);
    return (v && (v->type == JSON_NUMBER || v->type == JSON_BOOL)) ? v->num : 0;
}

int json_bool(const json *obj, const char *key) {
    return json_num(obj, key) != 0;
}

int json_count(const json *arr) {
    int n = 0;
    if (arr) for (json *c = arr->child; c; c = c->next) n++;
    return n;
}

void json_write_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = *s;
        if (c == '"' || c == '\\') { fputc('\\', f); fputc(c, f); }
        else if (c == '\n') fputs("\\n", f);
        else if (c == '\r') fputs("\\r", f);
        else if (c == '\t') fputs("\\t", f);
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}
