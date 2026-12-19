
#include "kernel.h"

#define LANG_TOKENS   8192
#define LANG_NODES    8192
#define LANG_FUNCS    64
#define LANG_FRAMES   80
#define LANG_VARS     64
#define LANG_PARAMS   8
#define LANG_STRPOOL  131072
#define LANG_STEPS    5000000

enum { VAL_INT = 1, VAL_STR = 2 };
enum { TK_EOF = 0, TK_NUM, TK_STR, TK_WORD, TK_PUNCT };

typedef struct {
    int kind;
    int line;
    long long num;
    char *sval;
    char text[40];
} Tok;

enum {
    N_BLOCK = 1, N_VARDECL, N_EXPR, N_IF, N_WHILE, N_FOR, N_RETURN,
    N_BREAK, N_CONTINUE, N_EMPTY
};
enum {
    E_NUM = 20, E_STR, E_VAR, E_BIN, E_UNARY, E_ASSIGN, E_CALL, E_INCDEC
};
enum {
    OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_EQ, OP_NE, OP_LT,
    OP_LE, OP_GT, OP_GE, OP_AND, OP_OR
};

typedef struct Node {
    int kind, op, line, flags;
    long long val;
    char *name, *name2, *sval;
    struct Node *a, *b, *c, *d, *next;
    struct Node *decl_next;
} Node;

typedef struct {
    char name[32];
    int nparams;
    char pname[LANG_PARAMS][24];
    int ptype[LANG_PARAMS];
    Node *body;
    int line;
} Func;

typedef struct {
    char name[24];
    int type;
    long long i;
    char *s;
} Var;

typedef struct {
    Var vars[LANG_VARS];
    int count;
    int parent;
} Frame;

typedef struct {
    Tok toks[LANG_TOKENS];
    int ntok, pos;
    Node nodes[LANG_NODES];
    int nnodes;
    Func funcs[LANG_FUNCS];
    int nfuncs;
    Frame frames[LANG_FRAMES];
    int nframes;
    char strpool[LANG_STRPOOL];
    int strpos;
    int implicit_vars;
    int trace, trace_count;
    int failed;
    int main_called;
    int err_line;
    char err_msg[160];
    long long steps;
    int steps_limited;
} Lang;

typedef struct {
    int type;
    long long i;
    char *s;
} Value;

static Lang G;
static Lang *L;
static char pre_buf[32768];
static char py_buf[32768];
static char src_buf[24576];




static void lang_fail(Lang *l, int line, const char *msg) {
    if (l->failed) return;
    l->failed = 1;
    l->err_line = line;
    strncpy(l->err_msg, msg, sizeof(l->err_msg) - 1);
    l->err_msg[sizeof(l->err_msg) - 1] = 0;
}

static char *sp_alloc(Lang *l, size_t n, int line) {
    n = (n + 1) & ~(size_t)1;
    if (l->strpos + (int)n > LANG_STRPOOL) { lang_fail(l, line, "string storage exhausted"); return NULL; }
    char *p = &l->strpool[l->strpos];
    l->strpos += (int)n;
    return p;
}

static char *sp_dup(Lang *l, const char *s, int line) {
    size_t n = strlen(s);
    char *p = sp_alloc(l, n + 1, line);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

static Value v_int(long long i) { Value v; v.type = VAL_INT; v.i = i; v.s = NULL; return v; }
static Value v_str(char *s) { Value v; v.type = VAL_STR; v.i = 0; v.s = s ? s : (char *)""; return v; }
static int truth(Value v) { return v.type == VAL_STR ? (v.s && v.s[0]) : (v.i != 0); }

static char *v_to_str(Lang *l, Value v, int line) {
    if (v.type == VAL_STR) return v.s ? v.s : (char *)"";
    char tmp[32];
    itoa_dec(v.i, tmp);
    return sp_dup(l, tmp, line);
}




static int out_add(char *out, size_t outsz, size_t *pos, const char *s) {
    size_t n = strlen(s);
    if (*pos + n >= outsz) return -1;
    memcpy(out + *pos, s, n);
    *pos += n;
    out[*pos] = 0;
    return 0;
}

static int out_addf(char *out, size_t outsz, size_t *pos, const char *fmt, ...) {
    char tmp[768];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof(tmp)) return -1;
    return out_add(out, outsz, pos, tmp);
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    return s;
}

static int ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}


static void replace_outside_strings(const char *in, char *out, size_t outsz, const char *from, const char *to) {
    size_t o = 0, fl = strlen(from), tl = strlen(to);
    int quote = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz;) {
        char c = in[i];
        if (quote) {
            out[o++] = c; i++;
            if (c == '\\' && in[i]) out[o++] = in[i++];
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; out[o++] = c; i++; continue; }
        if (strncmp(in + i, from, fl) == 0) {
            if (o + tl < outsz) { memcpy(out + o, to, tl); o += tl; }
            i += fl;
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = 0;
}


static int translate_generic(const char *lang, const char *src, char *out, size_t outsz, char *err, size_t errsz) {
    int is_cpp = strcmp(lang, "cpp") == 0;
    int is_cs = strcmp(lang, "csharp") == 0;
    size_t o = 0;
    out[0] = 0;
    const char *p = src;
    int lineno = 0;
    while (*p) {
        lineno++;
        const char *e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        if (len >= 700) { snprintf(err, errsz, "line %d: source line too long", lineno); return -1; }
        char line[768], work[768];
        memcpy(line, p, (size_t)len); line[len] = 0;
        if (line[len - 1] == '\r' && len > 0) line[len - 1] = 0;
        strcpy(work, line);
        char *t = trim(work);

        if ((t[0] == '#' && !is_cs) || (is_cs && strncmp(t, "using ", 6) == 0 && ends_with(t, ";"))) {
            if (out_add(out, outsz, &o, "\n") != 0) goto overflow;
            p = e ? e + 1 : p + strlen(p);
            continue;
        }
        if (is_cpp && strncmp(t, "using ", 6) == 0 && strstr(t, "namespace")) {
            if (out_add(out, outsz, &o, "\n") != 0) goto overflow;
            p = e ? e + 1 : p + strlen(p);
            continue;
        }

        char stage[768];
        if (is_cpp) {
            replace_outside_strings(line, stage, sizeof(stage), "std::", "");
        } else {
            strcpy(stage, line);
        }
        if (is_cs) {
            replace_outside_strings(stage, work, sizeof(work), "System.Console.", "Console.");
            replace_outside_strings(work, line, sizeof(line), "Console.WriteLine", "println");
            replace_outside_strings(line, stage, sizeof(stage), "Console.Write", "print");
            strcpy(stage, trim(stage));
        } else if (!is_cpp) {

        }

        char *s = trim(stage);
        if (is_cpp && strncmp(s, "cout", 4) == 0 && (s[4] == ' ' || s[4] == '\t' || s[4] == '<')) {

            int quote = 0, end = -1;
            for (int i = 4; s[i]; i++) {
                char c = s[i];
                if (quote) { if (c == '\\' && s[i + 1]) i++; else if (c == quote) quote = 0; continue; }
                if (c == '"' || c == '\'') { quote = c; continue; }
                if (c == ';') { end = i; break; }
            }
            if (end < 0) { snprintf(err, errsz, "line %d: cout statement needs a ';'", lineno); return -1; }

            int ind = (int)(s - stage);
            for (int k = 0; k < ind; k++) {
                if (out_add(out, outsz, &o, " ") != 0) goto overflow;
            }

            char expr[700];
            int elen = 0;
            int depth = 0; quote = 0;
            int pieces = 0;
            for (int i = 4; i <= end; i++) {
                char c = s[i];
                if (quote) {
                    if (elen < (int)sizeof(expr) - 1) expr[elen++] = c;
                    if (c == '\\' && i + 1 < end && elen < (int)sizeof(expr) - 1) expr[elen++] = s[++i];
                    else if (c == quote) quote = 0;
                    continue;
                }
                if (c == '"' || c == '\'') { quote = c; if (elen < (int)sizeof(expr) - 1) expr[elen++] = c; continue; }
                if (c == '(' || c == '[') depth++;
                if (c == ')' || c == ']') depth--;
                int split = (i == end) || (depth == 0 && c == '<' && s[i + 1] == '<');
                if (split) {
                    expr[elen] = 0;
                    char *part = trim(expr);
                    if (*part) {
                        if (strcmp(part, "endl") == 0) {
                            if (out_add(out, outsz, &o, "print(\"\\n\"); ") != 0) goto overflow;
                        } else if (strcmp(part, "flush") != 0) {
                            if (out_add(out, outsz, &o, "print(") != 0 || out_add(out, outsz, &o, part) != 0 ||
                                out_add(out, outsz, &o, "); ") != 0) goto overflow;
                        }
                        pieces++;
                    }
                    elen = 0;
                    if (i == end) break;
                    i++;
                } else if (elen < (int)sizeof(expr) - 1) {
                    expr[elen++] = c;
                }
            }
            if (out_add(out, outsz, &o, "\n") != 0) goto overflow;
            (void)pieces;
        } else {
            if (out_add(out, outsz, &o, stage) != 0 || out_add(out, outsz, &o, "\n") != 0) goto overflow;
        }
        p = e ? e + 1 : p + strlen(p);
    }
    return 0;
overflow:
    snprintf(err, errsz, "source is too large after translation");
    return -1;
}


static int py_kw_convert(const char *in, char *out, size_t outsz) {
    size_t o = 0;
    int i = 0;
    while (in[i]) {
        char c = in[i];
        if (c == '"' || c == '\'') {
            char q = c;
            if (o + 1 >= outsz) return -1;
            out[o++] = in[i++];
            while (in[i]) {
                if (o + 1 >= outsz) return -1;
                out[o++] = in[i];
                if (in[i] == '\\' && in[i + 1]) { i++; if (o + 1 >= outsz) return -1; out[o++] = in[i]; i++; continue; }
                if (in[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (is_alpha((uint8_t)c) || c == '_') {
            int st = i;
            while (is_alnum((uint8_t)in[i]) || in[i] == '_') i++;
            int n = i - st;
            char id[64];
            if (n >= (int)sizeof(id)) return -1;
            memcpy(id, in + st, (size_t)n); id[n] = 0;
            const char *rep = NULL;
            if (strcmp(id, "and") == 0) rep = "&&";
            else if (strcmp(id, "or") == 0) rep = "||";
            else if (strcmp(id, "not") == 0) rep = "!";
            else if (strcmp(id, "True") == 0) rep = "1";
            else if (strcmp(id, "False") == 0) rep = "0";
            else if (strcmp(id, "None") == 0) rep = "0";
            else if (strcmp(id, "print") == 0) {
                int k = i;
                while (in[k] == ' ' || in[k] == '\t') k++;
                if (in[k] == '(') rep = "println";
            }
            if (rep) {
                if (out_add(out, outsz, &o, rep) != 0) return -1;
            } else {
                if (out_add(out, outsz, &o, id) != 0) return -1;
            }
            continue;
        }
        if (o + 1 >= outsz) return -1;
        out[o++] = in[i++];
    }
    out[o] = 0;
    return 0;
}

static int translate_python(const char *src, char *out, size_t outsz, char *err, size_t errsz) {
    size_t o = 0;
    out[0] = 0;
    int stack[64];
    int top = 0;
    stack[0] = 0;
    const char *p = src;
    int lineno = 0;
    while (*p) {
        lineno++;
        const char *e = strchr(p, '\n');
        int rawlen = e ? (int)(e - p) : (int)strlen(p);
        if (rawlen >= 700) { snprintf(err, errsz, "line %d: source line too long", lineno); return -1; }
        char raw[768];
        memcpy(raw, p, (size_t)rawlen); raw[rawlen] = 0;
        if (rawlen > 0 && raw[rawlen - 1] == '\r') raw[rawlen - 1] = 0;
        p = e ? e + 1 : p + strlen(p);


        int quote = 0;
        for (int i = 0; raw[i]; i++) {
            char c = raw[i];
            if (quote) { if (c == '\\' && raw[i + 1]) i++; else if (c == quote) quote = 0; continue; }
            if (c == '"' || c == '\'') { quote = c; continue; }
            if (c == '#') { raw[i] = 0; break; }
        }
        int indent = 0;
        int i = 0;
        while (raw[i] == ' ' || raw[i] == '\t') { indent += raw[i] == '\t' ? 4 : 1; i++; }
        char *s = trim(raw + i);
        if (!*s) continue;
        if (s[0] == '@') { snprintf(err, errsz, "line %d: decorators are not supported", lineno); return -1; }
        if (strncmp(s, "import ", 7) == 0 || strcmp(s, "import") == 0 ||
            (strncmp(s, "from ", 5) == 0 && strstr(s, " import "))) {
            if (out_add(out, outsz, &o, "\n") != 0) goto pysmall;
            continue;
        }

        while (indent < stack[top]) {
            if (out_add(out, outsz, &o, "}\n") != 0) { snprintf(err, errsz, "source too large"); return -1; }
            top--;
        }
        if (indent > stack[top]) {
            if (top + 1 >= 64) { snprintf(err, errsz, "line %d: indentation too deep", lineno); return -1; }
            stack[++top] = indent;
        }

        size_t slen = strlen(s);
        char body[768];
        if (strncmp(s, "def ", 4) == 0 || strncmp(s, "async def ", 10) == 0) {
            const char *q = s + (s[0] == 'a' ? 10 : 4);
            if (!ends_with(s, ":")) { snprintf(err, errsz, "line %d: expected ':' after def", lineno); return -1; }
            char tmp[700]; strncpy(tmp, q, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0;
            tmp[strlen(tmp) - 1] = 0;
            char *sig = trim(tmp);
            char *lp = strchr(sig, '(');
            char *rp = lp ? strchr(lp, ')') : NULL;
            if (!lp || !rp) { snprintf(err, errsz, "line %d: bad function definition", lineno); return -1; }
            *lp = 0; *rp = 0;
            char tparams[512]; size_t tp = 0; tparams[0] = 0;
            char *argp = lp + 1;
            while (*argp) {
                char *comma = strchr(argp, ',');
                if (comma) *comma = 0;
                char *an = trim(argp);
                if (*an) {

                    char *sp = an;
                    while (*sp && *sp != ' ' && *sp != '\t') sp++;
                    int typed = (*sp != 0);
                    if (typed) *sp = 0;
                    int added = snprintf(tparams + tp, sizeof(tparams) - tp, "%s%s%s",
                                         tp ? ", " : "", typed ? an : "int ", typed ? sp + 1 : an);
                    if (added < 0 || tp + (size_t)added >= sizeof(tparams)) goto pysmall;
                    tp += (size_t)added;
                }
                if (!comma) break;
                argp = comma + 1;
            }
            if (out_addf(out, outsz, &o, "func %s(%s) {\n", trim(sig), tparams) != 0) goto pysmall;
        } else if (strncmp(s, "if ", 3) == 0) {
            if (!ends_with(s, ":")) { snprintf(err, errsz, "line %d: expected ':' after if", lineno); return -1; }
            char cond[700]; strncpy(cond, s + 3, sizeof(cond) - 1); cond[sizeof(cond) - 1] = 0;
            cond[strlen(cond) - 1] = 0;
            if (strstr(cond, "__name__")) strcpy(cond, "1");
            if (py_kw_convert(trim(cond), body, sizeof(body)) != 0) goto pysmall;
            if (out_addf(out, outsz, &o, "if (%s) {\n", body) != 0) goto pysmall;
        } else if (strncmp(s, "elif ", 5) == 0) {
            if (!ends_with(s, ":")) { snprintf(err, errsz, "line %d: expected ':' after elif", lineno); return -1; }
            char cond[700]; strncpy(cond, s + 5, sizeof(cond) - 1); cond[sizeof(cond) - 1] = 0;
            cond[strlen(cond) - 1] = 0;
            if (py_kw_convert(trim(cond), body, sizeof(body)) != 0) goto pysmall;
            if (out_addf(out, outsz, &o, "else if (%s) {\n", body) != 0) goto pysmall;
        } else if (strcmp(s, "else:") == 0) {
            if (out_add(out, outsz, &o, "else {\n") != 0) goto pysmall;
        } else if (strncmp(s, "while ", 6) == 0) {
            if (!ends_with(s, ":")) { snprintf(err, errsz, "line %d: expected ':' after while", lineno); return -1; }
            char cond[700]; strncpy(cond, s + 6, sizeof(cond) - 1); cond[sizeof(cond) - 1] = 0;
            cond[strlen(cond) - 1] = 0;
            if (py_kw_convert(trim(cond), body, sizeof(body)) != 0) goto pysmall;
            if (out_addf(out, outsz, &o, "while (%s) {\n", body) != 0) goto pysmall;
        } else if (strncmp(s, "for ", 4) == 0) {
            if (!ends_with(s, ":")) { snprintf(err, errsz, "line %d: expected ':' after for", lineno); return -1; }
            char tmp[700]; strncpy(tmp, s + 4, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0;
            tmp[strlen(tmp) - 1] = 0;
            char *in = strstr(tmp, " in ");
            char *rp = strstr(tmp, "range(");
            if (!in || !rp || !ends_with(tmp, ")")) { snprintf(err, errsz, "line %d: only 'for x in range(...)' is supported", lineno); return -1; }
            *in = 0;
            char *var = trim(tmp);
            if (!is_alpha((uint8_t)var[0]) && var[0] != '_') { snprintf(err, errsz, "line %d: bad loop variable", lineno); return -1; }
            char *args = rp + 6;
            args[strlen(args) - 1] = 0;
            char *parts[3]; int np = 0;
            char *q = args;
            int depth = 0; quote = 0; char *st = q;
            for (;; q++) {
                char c = *q;
                if (quote) { if (c == '\\' && q[1]) q++; else if (c == quote) quote = 0; continue; }
                if (c == '"' || c == '\'') { quote = c; continue; }
                if (c == '(' || c == '[') depth++;
                if (c == ')' || c == ']') depth--;
                if ((c == ',' && depth == 0) || c == 0) {
                    if (np >= 3) { snprintf(err, errsz, "line %d: range() takes 1 to 3 arguments", lineno); return -1; }
                    *q = 0; parts[np++] = trim(st); st = q + 1;
                    if (!c) break;
                }
            }
            if (np < 1 || !*parts[0] || np == 3 && !*parts[2]) { snprintf(err, errsz, "line %d: empty range() argument", lineno); return -1; }
            char a[256], b[256], inc[256], condop[4] = "<";
            if (np == 1) { strcpy(a, "0"); strncpy(b, parts[0], sizeof(b) - 1); b[sizeof(b) - 1] = 0; strcpy(inc, "1"); }
            else {
                strncpy(a, parts[0], sizeof(a) - 1); a[sizeof(a) - 1] = 0;
                strncpy(b, parts[1], sizeof(b) - 1); b[sizeof(b) - 1] = 0;
                if (np == 3) { strncpy(inc, parts[2], sizeof(inc) - 1); inc[sizeof(inc) - 1] = 0; }
                else strcpy(inc, "1");
                char *it = trim(inc);
                if (it[0] == '-') strcpy(condop, ">");
            }
            char ca[320], cb[320], ci[320];
            if (py_kw_convert(a, ca, sizeof(ca)) != 0 || py_kw_convert(b, cb, sizeof(cb)) != 0 ||
                py_kw_convert(inc, ci, sizeof(ci)) != 0) goto pysmall;
            if (out_addf(out, outsz, &o, "for (int %s = (%s); %s %s (%s); %s += (%s)) {\n",
                         var, ca, var, condop, cb, var, ci) != 0) goto pysmall;
        } else if (strcmp(s, "pass") == 0) {
            if (out_add(out, outsz, &o, ";\n") != 0) goto pysmall;
        } else if (strncmp(s, "return", 6) == 0 && (s[6] == 0 || s[6] == ' ' || s[6] == '\t')) {
            char *rest = trim(s + 6);
            if (!*rest) {
                if (out_add(out, outsz, &o, "return;\n") != 0) goto pysmall;
            } else {
                if (py_kw_convert(rest, body, sizeof(body)) != 0) goto pysmall;
                if (out_addf(out, outsz, &o, "return %s;\n", body) != 0) goto pysmall;
            }
        } else if (strcmp(s, "break") == 0) {
            if (out_add(out, outsz, &o, "break;\n") != 0) goto pysmall;
        } else if (strcmp(s, "continue") == 0) {
            if (out_add(out, outsz, &o, "continue;\n") != 0) goto pysmall;
        } else if (ends_with(s, ":")) {
            snprintf(err, errsz, "line %d: unsupported Python statement", lineno);
            return -1;
        } else {
            if (py_kw_convert(s, body, sizeof(body)) != 0) goto pysmall;
            (void)slen;
            if (out_addf(out, outsz, &o, "%s;\n", body) != 0) goto pysmall;
        }
    }
    while (top > 0) {
        if (out_add(out, outsz, &o, "}\n") != 0) goto pysmall;
        top--;
    }
    return 0;
pysmall:
    snprintf(err, errsz, "source is too large after translation");
    return -1;
}




static int is_punct_start(char c) {
    return c && strchr("+-*/%(){}[];,<>=!&|^~?:.", c) != NULL;
}

static int lex_source(Lang *l, const char *src) {
    l->ntok = 0;
    l->strpos = 0;
    int line = 1;
    int i = 0;
    while (src[i]) {
        char c = src[i];
        if (c == '\n') { line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if (c == '#') { while (src[i] && src[i] != '\n') i++; continue; }
        if (c == '/' && src[i + 1] == '/') { while (src[i] && src[i] != '\n') i++; continue; }
        if (c == '/' && src[i + 1] == '*') {
            i += 2;
            while (src[i] && !(src[i] == '*' && src[i + 1] == '/')) { if (src[i] == '\n') line++; i++; }
            if (src[i]) i += 2;
            continue;
        }
        if (l->ntok >= LANG_TOKENS - 1) { lang_fail(l, line, "too many tokens"); return -1; }
        Tok *t = &l->toks[l->ntok];
        memset(t, 0, sizeof(*t));
        t->line = line;

        if (is_digit((uint8_t)c)) {
            long long v = 0;
            if (c == '0' && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                int any = 0;
                while (is_digit((uint8_t)src[i]) || (to_lower((uint8_t)src[i]) >= 'a' && to_lower((uint8_t)src[i]) <= 'f')) {
                    int d = is_digit((uint8_t)src[i]) ? src[i] - '0' : to_lower((uint8_t)src[i]) - 'a' + 10;
                    v = v * 16 + d; i++; any = 1;
                }
                if (!any) { lang_fail(l, line, "bad hex number"); return -1; }
            } else {
                while (is_digit((uint8_t)src[i])) { v = v * 10 + (src[i] - '0'); i++; }
            }
            while (src[i] == 'u' || src[i] == 'U' || src[i] == 'l' || src[i] == 'L') i++;
            t->kind = TK_NUM; t->num = v;
            l->ntok++;
            continue;
        }
        if (is_alpha((uint8_t)c) || c == '_') {
            int n = 0;
            while (is_alnum((uint8_t)src[i]) || src[i] == '_') {
                if (n < (int)sizeof(t->text) - 1) t->text[n++] = src[i];
                i++;
            }
            t->text[n] = 0;
            t->kind = TK_WORD;
            l->ntok++;
            continue;
        }
        if (c == '"') {
            i++;
            char tmp[768];
            int n = 0;
            while (src[i] && src[i] != '"') {
                char ch = src[i++];
                if (ch == '\\' && src[i]) {
                    char e = src[i++];
                    switch (e) {
                    case 'n': ch = '\n'; break;
                    case 't': ch = '\t'; break;
                    case 'r': ch = '\r'; break;
                    case '0': ch = 0; break;
                    case '\\': ch = '\\'; break;
                    case '"': ch = '"'; break;
                    case '\'': ch = '\''; break;
                    default: ch = e; break;
                    }
                }
                if (n >= (int)sizeof(tmp) - 1) { lang_fail(l, line, "string literal too long"); return -1; }
                tmp[n++] = ch;
            }
            if (src[i] != '"') { lang_fail(l, line, "unterminated string"); return -1; }
            i++;
            tmp[n] = 0;
            char *s = sp_alloc(l, (size_t)n + 1, line);
            if (!s) return -1;
            memcpy(s, tmp, (size_t)n + 1);
            t->kind = TK_STR; t->sval = s;
            l->ntok++;
            continue;
        }
        if (c == '\'') {
            i++;
            if (!src[i]) { lang_fail(l, line, "unterminated character literal"); return -1; }
            char ch = src[i++];
            if (ch == '\\' && src[i]) {
                char e = src[i++];
                switch (e) {
                case 'n': ch = '\n'; break;
                case 't': ch = '\t'; break;
                case 'r': ch = '\r'; break;
                case '0': ch = 0; break;
                case '\\': ch = '\\'; break;
                case '\'': ch = '\''; break;
                case '"': ch = '"'; break;
                default: ch = e; break;
                }
            }
            if (src[i] != '\'') { lang_fail(l, line, "bad character literal"); return -1; }
            i++;
            t->kind = TK_NUM; t->num = (unsigned char)ch;
            l->ntok++;
            continue;
        }
        if (is_punct_start(c)) {
            static const char *two[] = { "==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", NULL };
            int n = 0;
            for (int k = 0; two[k]; k++) {
                if (src[i] == two[k][0] && src[i + 1] == two[k][1]) {
                    t->text[0] = src[i]; t->text[1] = src[i + 1]; t->text[2] = 0; i += 2; n = 2; break;
                }
            }
            if (!n) { t->text[0] = c; t->text[1] = 0; i++; }
            t->kind = TK_PUNCT;
            l->ntok++;
            continue;
        }
        lang_fail(l, line, "unexpected character");
        return -1;
    }
    Tok *t = &l->toks[l->ntok];
    memset(t, 0, sizeof(*t));
    t->kind = TK_EOF; t->line = line;
    return 0;
}




static Tok *cur(Lang *l) { return &l->toks[l->pos]; }
static Tok *peek(Lang *l, int n) {
    int i = l->pos + n;
    if (i >= l->ntok) i = l->ntok;
    return &l->toks[i];
}
static int at(Lang *l, const char *s) { return cur(l)->kind != TK_EOF && strcmp(cur(l)->text, s) == 0; }
static int accept(Lang *l, const char *s) { if (at(l, s)) { l->pos++; return 1; } return 0; }
static int expect(Lang *l, const char *s) {
    if (accept(l, s)) return 1;
    char msg[96];
    snprintf(msg, sizeof(msg), "expected '%s' before '%s'", s, cur(l)->kind == TK_EOF ? "end of file" : cur(l)->text);
    lang_fail(l, cur(l)->line, msg);
    return 0;
}
static char *expect_ident(Lang *l) {
    if (cur(l)->kind != TK_WORD) { lang_fail(l, cur(l)->line, "expected identifier"); return NULL; }
    return l->toks[l->pos++].text;
}

static Node *new_node(Lang *l, int kind, int line) {
    if (l->nnodes >= LANG_NODES) { lang_fail(l, line, "program is too complex (node limit)"); return &l->nodes[LANG_NODES - 1]; }
    Node *n = &l->nodes[l->nnodes++];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    n->line = line;
    return n;
}

static int is_qualifier(const char *s) {
    static const char *q[] = { "public", "private", "protected", "static", "const", "inline",
        "virtual", "override", "final", "sealed", "abstract", "readonly", "extern", "register",
        "volatile", "synchronized", "async", NULL };
    for (int i = 0; q[i]; i++) if (strcmp(s, q[i]) == 0) return 1;
    return 0;
}
static int is_type_word(const char *s) {
    static const char *t[] = { "int", "long", "short", "char", "bool", "float", "double", "void",
        "string", "var", "auto", "func", "unsigned", "signed", "size_t", "byte", "sbyte",
        "uint", "ulong", "ushort", "object", "decimal", "String", "Int32", "Int64", "Boolean", NULL };
    for (int i = 0; t[i]; i++) if (strcmp(s, t[i]) == 0) return 1;
    return 0;
}
static void skip_qualifiers(Lang *l) {
    while (cur(l)->kind == TK_WORD && is_qualifier(cur(l)->text)) l->pos++;
}


static void skip_array_suffix(Lang *l) {
    while (at(l, "[")) {
        int depth = 0;
        while (cur(l)->kind != TK_EOF) {
            if (at(l, "[")) { depth++; l->pos++; }
            else if (at(l, "]")) { depth--; l->pos++; if (depth <= 0) break; }
            else l->pos++;
        }
    }
}

static Node *parse_expr(Lang *l);
static Node *parse_statement(Lang *l);
static Node *parse_block(Lang *l);

static int parse_type(Lang *l, int *base_str) {
    *base_str = 0;
    if (cur(l)->kind != TK_WORD || !is_type_word(cur(l)->text)) {
        lang_fail(l, cur(l)->line, "expected a type");
        return 0;
    }
    const char *base = cur(l)->text;
    l->pos++;

    if (strcmp(base, "unsigned") == 0 || strcmp(base, "signed") == 0) {
        if (cur(l)->kind == TK_WORD && is_type_word(cur(l)->text)) l->pos++;
    } else if (strcmp(base, "long") == 0) {
        if (at(l, "long") || at(l, "int") || at(l, "double")) l->pos++;
    }
    if (strcmp(base, "string") == 0 || strcmp(base, "String") == 0) *base_str = 1;
    return 1;
}

static Node *parse_decl_after_type(Lang *l, int base_str, int consume_semi) {
    Node *head = NULL, **tail = &head;
    int line = cur(l)->line;
    for (;;) {
        int str = base_str;
        while (accept(l, "*") || accept(l, "&")) { if (base_str) str = 1; }
        skip_array_suffix(l);
        char *name = expect_ident(l);
        if (!name) return head;
        skip_array_suffix(l);
        Node *init = NULL;
        if (accept(l, "=")) init = parse_expr(l);
        Node *n = new_node(l, N_VARDECL, line);
        n->name = name;
        n->flags = str ? VAL_STR : VAL_INT;
        n->a = init;
        *tail = n; tail = &n->decl_next;
        if (!accept(l, ",")) break;
    }
    if (consume_semi) expect(l, ";");
    return head;
}

static int parse_params(Lang *l, Func *f) {
    expect(l, "(");
    f->nparams = 0;
    if (accept(l, ")")) return 0;
    if (at(l, "void") && peek(l, 1)->text[0] == ')' && peek(l, 1)->text[1] == 0) {
        l->pos += 2;
        return 0;
    }
    for (;;) {
        skip_qualifiers(l);
        int base_str = 0;
        if (!parse_type(l, &base_str)) return -1;
        int str = base_str;
        while (accept(l, "*") || accept(l, "&")) { if (base_str) str = 1; }
        skip_array_suffix(l);
        char *name = expect_ident(l);
        if (!name) return -1;
        skip_array_suffix(l);
        if (f->nparams >= LANG_PARAMS) { lang_fail(l, cur(l)->line, "too many function parameters"); return -1; }
        strncpy(f->pname[f->nparams], name, sizeof(f->pname[0]) - 1);
        f->pname[f->nparams][sizeof(f->pname[0]) - 1] = 0;
        f->ptype[f->nparams] = str ? VAL_STR : VAL_INT;
        f->nparams++;
        if (!accept(l, ",")) break;
    }
    expect(l, ")");
    return 0;
}

static Node *parse_primary(Lang *l) {
    Tok *t = cur(l);
    if (t->kind == TK_NUM) {
        l->pos++;
        Node *n = new_node(l, E_NUM, t->line);
        n->val = t->num;
        return n;
    }
    if (t->kind == TK_STR) {
        l->pos++;
        Node *n = new_node(l, E_STR, t->line);
        n->sval = t->sval;
        return n;
    }
    if (accept(l, "(")) {
        Node *n = parse_expr(l);
        expect(l, ")");
        return n;
    }
    if (t->kind == TK_WORD) {
        if (strcmp(t->text, "true") == 0 || strcmp(t->text, "True") == 0) { l->pos++; Node *n = new_node(l, E_NUM, t->line); n->val = 1; return n; }
        if (strcmp(t->text, "false") == 0 || strcmp(t->text, "False") == 0) { l->pos++; Node *n = new_node(l, E_NUM, t->line); n->val = 0; return n; }
        char *name = t->text;
        int line = t->line;
        l->pos++;
        if (accept(l, "(")) {
            Node *call = new_node(l, E_CALL, line);
            call->name = name;
            Node *head = NULL, **tail = &head;
            if (!accept(l, ")")) {
                for (;;) {
                    Node *arg = parse_expr(l);
                    *tail = arg; tail = &arg->next;
                    if (accept(l, ")")) break;
                    expect(l, ",");
                }
            }
            call->a = head;
            return call;
        }
        Node *n = new_node(l, E_VAR, line);
        n->name = name;
        return n;
    }
    lang_fail(l, t->line, "expected expression");
    l->pos++;
    return new_node(l, E_NUM, t->line);
}

static Node *parse_postfix(Lang *l) {
    Node *n = parse_primary(l);
    for (;;) {
        if (accept(l, "++") || accept(l, "--")) {
            int op = strcmp(l->toks[l->pos - 1].text, "++") == 0 ? 1 : -1;
            Node *u = new_node(l, E_INCDEC, n->line);
            u->a = n; u->flags = 1; u->op = op;
            n = u;
        } else break;
    }
    return n;
}

static Node *parse_unary(Lang *l) {
    if (accept(l, "!") || accept(l, "-") || accept(l, "+")) {
        char opc = l->toks[l->pos - 1].text[0];
        Node *n = new_node(l, E_UNARY, cur(l)->line);
        n->op = opc;
        n->a = parse_unary(l);
        return n;
    }
    if (at(l, "++") || at(l, "--")) {
        int op = at(l, "++") ? 1 : -1;
        int line = cur(l)->line;
        l->pos++;
        Node *n = new_node(l, E_INCDEC, line);
        n->op = op; n->flags = 0; n->a = parse_unary(l);
        return n;
    }
    return parse_postfix(l);
}

static int binop_code(const char *s) {
    if (strcmp(s, "+") == 0) return OP_ADD;
    if (strcmp(s, "-") == 0) return OP_SUB;
    if (strcmp(s, "*") == 0) return OP_MUL;
    if (strcmp(s, "/") == 0) return OP_DIV;
    if (strcmp(s, "%") == 0) return OP_MOD;
    if (strcmp(s, "==") == 0) return OP_EQ;
    if (strcmp(s, "!=") == 0) return OP_NE;
    if (strcmp(s, "<") == 0) return OP_LT;
    if (strcmp(s, "<=") == 0) return OP_LE;
    if (strcmp(s, ">") == 0) return OP_GT;
    if (strcmp(s, ">=") == 0) return OP_GE;
    if (strcmp(s, "&&") == 0) return OP_AND;
    if (strcmp(s, "||") == 0) return OP_OR;
    return 0;
}

static Node *parse_binary(Lang *l, int min_prec);
static int prec_of(int op) {
    switch (op) {
    case OP_OR: return 1;
    case OP_AND: return 2;
    case OP_EQ: case OP_NE: return 3;
    case OP_LT: case OP_LE: case OP_GT: case OP_GE: return 4;
    case OP_ADD: case OP_SUB: return 5;
    case OP_MUL: case OP_DIV: case OP_MOD: return 6;
    default: return 0;
    }
}

static Node *parse_binary(Lang *l, int min_prec) {
    Node *left = parse_unary(l);
    for (;;) {
        int op = (cur(l)->kind == TK_PUNCT) ? binop_code(cur(l)->text) : 0;
        int prec = prec_of(op);
        if (prec == 0 || prec < min_prec) break;
        int line = cur(l)->line;
        l->pos++;
        Node *right = parse_binary(l, prec + 1);
        Node *n = new_node(l, E_BIN, line);
        n->op = op; n->a = left; n->b = right;
        left = n;
    }
    return left;
}

static Node *parse_expr(Lang *l) {
    Node *left = parse_binary(l, 1);
    if (cur(l)->kind == TK_PUNCT) {
        int op = 0;
        if (at(l, "=")) op = 0;
        else if (at(l, "+=")) op = OP_ADD;
        else if (at(l, "-=")) op = OP_SUB;
        else if (at(l, "*=")) op = OP_MUL;
        else if (at(l, "/=")) op = OP_DIV;
        else if (at(l, "%=")) op = OP_MOD;
        if (op || at(l, "=")) {
            int line = cur(l)->line;
            l->pos++;
            Node *n = new_node(l, E_ASSIGN, line);
            n->op = op;
            n->a = left;
            n->b = parse_expr(l);
            return n;
        }
    }
    return left;
}

static Node *parse_for(Lang *l) {
    int line = cur(l)->line;
    l->pos++;
    Node *n = new_node(l, N_FOR, line);
    expect(l, "(");
    if (!accept(l, ";")) {
        int save = l->pos;
        skip_qualifiers(l);
        if (cur(l)->kind == TK_WORD && is_type_word(cur(l)->text)) {
            int base_str = 0;
            parse_type(l, &base_str);
            n->a = parse_decl_after_type(l, base_str, 0);
        } else {
            l->pos = save;
            Node *e = parse_expr(l);
            Node *st = new_node(l, N_EXPR, e->line);
            st->a = e;
            n->a = st;
        }
        expect(l, ";");
    }
    if (!at(l, ";")) n->b = parse_expr(l);
    expect(l, ";");
    if (!at(l, ")")) n->c = parse_expr(l);
    expect(l, ")");
    n->d = parse_statement(l);
    return n;
}

static Node *parse_statement(Lang *l) {
    int line = cur(l)->line;
    if (at(l, "{")) return parse_block(l);
    if (accept(l, ";")) return new_node(l, N_EMPTY, line);
    if (accept(l, "if")) {
        Node *n = new_node(l, N_IF, line);
        expect(l, "(");
        n->a = parse_expr(l);
        expect(l, ")");
        n->b = parse_statement(l);
        if (accept(l, "else")) n->c = parse_statement(l);
        return n;
    }
    if (accept(l, "while")) {
        Node *n = new_node(l, N_WHILE, line);
        expect(l, "(");
        n->a = parse_expr(l);
        expect(l, ")");
        n->b = parse_statement(l);
        return n;
    }
    if (at(l, "for")) return parse_for(l);
    if (accept(l, "return")) {
        Node *n = new_node(l, N_RETURN, line);
        if (!at(l, ";")) n->a = parse_expr(l);
        expect(l, ";");
        return n;
    }
    if (accept(l, "break")) { expect(l, ";"); return new_node(l, N_BREAK, line); }
    if (accept(l, "continue")) { expect(l, ";"); return new_node(l, N_CONTINUE, line); }

    int save = l->pos;
    skip_qualifiers(l);
    if (cur(l)->kind == TK_WORD && is_type_word(cur(l)->text)) {
        int base_str = 0;
        parse_type(l, &base_str);
        return parse_decl_after_type(l, base_str, 1);
    }
    l->pos = save;
    Node *e = parse_expr(l);
    expect(l, ";");
    Node *n = new_node(l, N_EXPR, line);
    n->a = e;
    return n;
}

static Node *parse_block(Lang *l) {
    int line = cur(l)->line;
    expect(l, "{");
    Node *b = new_node(l, N_BLOCK, line);
    Node *head = NULL, **tail = &head;
    while (!at(l, "}") && cur(l)->kind != TK_EOF && !l->failed) {
        Node *s = parse_statement(l);
        while (s) {
            Node *next = s->decl_next;
            s->decl_next = NULL;
            s->next = NULL;
            *tail = s;
            tail = &s->next;
            s = next;
        }
    }
    expect(l, "}");
    b->a = head;
    return b;
}

static void append_top(Node **head, Node ***tail, Node *s) {
    while (s) {
        Node *next = s->decl_next;
        s->decl_next = NULL;
        s->next = NULL;
        **tail = s;
        *tail = &s->next;
        s = next;
    }
}

static Func *find_func(Lang *l, const char *name) {
    for (int i = 0; i < l->nfuncs; i++) if (strcmp(l->funcs[i].name, name) == 0) return &l->funcs[i];
    return NULL;
}

static void parse_toplevel_item(Lang *l, Node **head, Node ***tail) {
    int save = l->pos;
    skip_qualifiers(l);
    if (at(l, "class") || at(l, "struct") || at(l, "record")) {
        l->pos++;
        if (expect_ident(l) == NULL) return;
        expect(l, "{");
        while (!at(l, "}") && cur(l)->kind != TK_EOF && !l->failed) parse_toplevel_item(l, head, tail);
        expect(l, "}");
        return;
    }
    if (at(l, "namespace")) {
        l->pos++;
        if (expect_ident(l) == NULL) return;
        while (accept(l, ".")) { if (expect_ident(l) == NULL) return; }
        expect(l, "{");
        while (!at(l, "}") && cur(l)->kind != TK_EOF && !l->failed) parse_toplevel_item(l, head, tail);
        expect(l, "}");
        return;
    }
    l->pos = save;
    skip_qualifiers(l);
    if (cur(l)->kind == TK_WORD && is_type_word(cur(l)->text)) {
        int base_str = 0, line = cur(l)->line;
        int save2 = l->pos;
        parse_type(l, &base_str);
        int str = base_str;
        while (accept(l, "*") || accept(l, "&")) { if (base_str) str = 1; }

        if (cur(l)->kind == TK_WORD && peek(l, 1)->kind == TK_PUNCT && peek(l, 1)->text[0] == '(') {
            char *name = expect_ident(l);
            if (!name) return;
            skip_array_suffix(l);
            if (l->nfuncs >= LANG_FUNCS) { lang_fail(l, line, "too many functions"); return; }
            Func *f = &l->funcs[l->nfuncs];
            memset(f, 0, sizeof(*f));
            strncpy(f->name, name, sizeof(f->name) - 1);
            f->line = line;
            if (parse_params(l, f) != 0) return;
            f->body = parse_block(l);
            l->nfuncs++;
            return;
        }

        l->pos = save2;
        parse_type(l, &base_str);
        str = base_str;
        while (accept(l, "*") || accept(l, "&")) { if (base_str) str = 1; }
        Node *decls = parse_decl_after_type(l, str, 1);
        append_top(head, tail, decls);
        return;
    }

    if (cur(l)->kind == TK_WORD && (strcmp(cur(l)->text, "main") == 0 || strcmp(cur(l)->text, "Main") == 0) &&
        peek(l, 1)->kind == TK_PUNCT && peek(l, 1)->text[0] == '(') {
        int line = cur(l)->line;
        char *name = expect_ident(l);
        if (!name) return;
        skip_array_suffix(l);
        if (l->nfuncs >= LANG_FUNCS) { lang_fail(l, line, "too many functions"); return; }
        Func *f = &l->funcs[l->nfuncs];
        memset(f, 0, sizeof(*f));
        strncpy(f->name, name, sizeof(f->name) - 1);
        f->line = line;
        if (parse_params(l, f) != 0) return;
        f->body = parse_block(l);
        l->nfuncs++;
        return;
    }
    l->pos = save;
    Node *s = parse_statement(l);
    append_top(head, tail, s);
}

static Node *parse_program(Lang *l) {
    Node *head = NULL, **tail = &head;
    while (cur(l)->kind != TK_EOF && !l->failed) parse_toplevel_item(l, &head, &tail);
    return head;
}




static Value eval_expr(Lang *l, Node *n, int cur_frame);
static int exec_stmt(Lang *l, Node *n, int cur_frame, int *flow, Value *ret);

static Frame *frame_at(Lang *l, int idx) { return &l->frames[idx]; }

static Var *find_var(Lang *l, int cur_frame, const char *name, int *owner) {
    int f = cur_frame;
    int guard = 0;
    while (f >= 0 && guard++ < LANG_FRAMES) {
        Frame *fr = frame_at(l, f);
        for (int i = 0; i < fr->count; i++) {
            if (strcmp(fr->vars[i].name, name) == 0) { if (owner) *owner = f; return &fr->vars[i]; }
        }
        if (f == 0) break;
        f = fr->parent;
    }
    return NULL;
}

static Var *define_var(Lang *l, int cur_frame, const char *name, int type, int line) {
    Frame *fr = frame_at(l, cur_frame);
    for (int i = 0; i < fr->count; i++) {
        if (strcmp(fr->vars[i].name, name) == 0) { fr->vars[i].type = type; return &fr->vars[i]; }
    }
    if (fr->count >= LANG_VARS) { lang_fail(l, line, "too many variables in scope"); return NULL; }
    Var *v = &fr->vars[fr->count++];
    memset(v, 0, sizeof(*v));
    strncpy(v->name, name, sizeof(v->name) - 1);
    v->type = type;
    return v;
}

static int push_frame(Lang *l, int parent, int line) {
    if (l->nframes >= LANG_FRAMES) { lang_fail(l, line, "call/block stack overflow"); return -1; }
    Frame *fr = &l->frames[l->nframes];
    memset(fr, 0, sizeof(*fr));
    fr->parent = parent;
    return l->nframes++;
}

static Value call_function(Lang *l, Func *f, Value *args, int argc, int line);

static void print_value(Lang *l, Value v, int line) {
    char *s = v_to_str(l, v, line);
    if (s) term_write(s);
}

static int builtin_call(Lang *l, const char *name, Value *argv, int argc, int line, Value *out) {
    *out = v_int(0);
    if (strcmp(name, "print") == 0) {
        for (int i = 0; i < argc; i++) print_value(l, argv[i], line);
        return 1;
    }
    if (strcmp(name, "println") == 0) {
        for (int i = 0; i < argc; i++) {
            if (i) term_putc(' ');
            print_value(l, argv[i], line);
        }
        term_putc('\n');
        return 1;
    }
    if (strcmp(name, "puts") == 0) {
        if (argc >= 1) print_value(l, argv[0], line);
        term_putc('\n');
        return 1;
    }
    if (strcmp(name, "putchar") == 0) {
        term_putc((char)(argc ? argv[0].i : 0));
        return 1;
    }
    if (strcmp(name, "printf") == 0) {
        if (argc < 1) { lang_fail(l, line, "printf needs a format string"); return 1; }
        char *fmt = v_to_str(l, argv[0], line);
        int ai = 1;
        for (int i = 0; fmt && fmt[i]; i++) {
            if (fmt[i] != '%') { term_putc(fmt[i]); continue; }
            i++;
            if (fmt[i] == '%') { term_putc('%'); continue; }
            while (fmt[i] == 'l' || fmt[i] == 'h' || fmt[i] == 'z') i++;
            char sp = fmt[i];
            if (!sp) break;
            if (ai >= argc) { lang_fail(l, line, "printf: not enough arguments"); return 1; }
            Value v = argv[ai++];
            if (sp == 'd' || sp == 'i') {
                char tmp[32]; itoa_dec(v.type == VAL_STR ? atol(v.s) : v.i, tmp); term_write(tmp);
            } else if (sp == 'u') {
                char tmp[32]; itoa_dec(v.type == VAL_STR ? atol(v.s) : v.i, tmp); term_write(tmp);
            } else if (sp == 'x' || sp == 'X') {
                char tmp[32]; itoa_hex((uint64_t)(v.type == VAL_STR ? atol(v.s) : v.i), tmp);
                if (sp == 'X') for (char *q = tmp; *q; q++) *q = (char)to_upper((uint8_t)*q);
                term_write(tmp);
            } else if (sp == 's') {
                print_value(l, v, line);
            } else if (sp == 'c') {
                term_putc((char)(v.type == VAL_STR && v.s ? v.s[0] : v.i));
            } else {
                term_putc('%'); term_putc(sp);
            }
        }
        return 1;
    }
    if (strcmp(name, "str") == 0 || strcmp(name, "String") == 0) {
        char *s = argc ? v_to_str(l, argv[0], line) : sp_dup(l, "", line);
        *out = v_str(s);
        return 1;
    }
    if (strcmp(name, "int") == 0 || strcmp(name, "long") == 0 || strcmp(name, "Int32") == 0 || strcmp(name, "Int64") == 0) {
        if (argc) *out = v_int(argv[0].type == VAL_STR ? atol(argv[0].s) : argv[0].i);
        return 1;
    }
    if (strcmp(name, "bool") == 0) { *out = v_int(argc ? truth(argv[0]) : 0); return 1; }
    if (strcmp(name, "len") == 0 || strcmp(name, "strlen") == 0) {
        if (!argc) { *out = v_int(0); return 1; }
        if (argv[0].type == VAL_STR) *out = v_int((long long)strlen(argv[0].s));
        else { char tmp[32]; itoa_dec(argv[0].i, tmp); *out = v_int((long long)strlen(tmp)); }
        return 1;
    }
    if (strcmp(name, "abs") == 0) { *out = v_int(argc ? (argv[0].i < 0 ? -argv[0].i : argv[0].i) : 0); return 1; }
    if (strcmp(name, "min") == 0 || strcmp(name, "max") == 0) {
        if (argc < 2) { *out = v_int(0); return 1; }
        long long a = argv[0].i, b = argv[1].i;
        *out = v_int(strcmp(name, "min") == 0 ? (a < b ? a : b) : (a > b ? a : b));
        return 1;
    }
    if (strcmp(name, "pow") == 0) {
        if (argc < 2) { *out = v_int(0); return 1; }
        long long base = argv[0].i, exp = argv[1].i, res = 1;
        if (exp < 0) exp = 0;
        while (exp-- > 0 && !l->failed) res *= base;
        *out = v_int(res);
        return 1;
    }
    return 0;
}

static Value eval_call(Lang *l, Node *n, int cur_frame) {
    Value argv[LANG_PARAMS];
    int argc = 0;
    for (Node *a = n->a; a; a = a->next) {
        if (argc >= LANG_PARAMS) { lang_fail(l, n->line, "too many arguments"); return v_int(0); }
        argv[argc++] = eval_expr(l, a, cur_frame);
        if (l->failed) return v_int(0);
    }
    Value out = v_int(0);
    if (builtin_call(l, n->name, argv, argc, n->line, &out)) return out;
    Func *f = find_func(l, n->name);
    if (!f) {
        char msg[96];
        snprintf(msg, sizeof(msg), "unknown function '%s'", n->name);
        lang_fail(l, n->line, msg);
        return v_int(0);
    }
    if (argc > f->nparams) {
        char msg[96]; snprintf(msg, sizeof(msg), "too many arguments to '%s'", n->name);
        lang_fail(l, n->line, msg);
        return v_int(0);
    }
    return call_function(l, f, argv, argc, n->line);
}

static Value apply_binop(Lang *l, int op, Value a, Value b, int line) {
    if (op == OP_AND) return v_int(truth(a) && truth(b));
    if (op == OP_OR) return v_int(truth(a) || truth(b));
    if (op == OP_ADD && (a.type == VAL_STR || b.type == VAL_STR)) {
        char *sa = v_to_str(l, a, line), *sb = v_to_str(l, b, line);
        if (!sa || !sb) return v_int(0);
        size_t la = strlen(sa), lb = strlen(sb);
        char *r = sp_alloc(l, la + lb + 1, line);
        if (!r) return v_int(0);
        memcpy(r, sa, la); memcpy(r + la, sb, lb + 1);
        return v_str(r);
    }
    if (a.type == VAL_STR || b.type == VAL_STR) {
        char *sa = v_to_str(l, a, line), *sb = v_to_str(l, b, line);
        int c = strcmp(sa, sb);
        switch (op) {
        case OP_EQ: return v_int(c == 0);
        case OP_NE: return v_int(c != 0);
        case OP_LT: return v_int(c < 0);
        case OP_LE: return v_int(c <= 0);
        case OP_GT: return v_int(c > 0);
        case OP_GE: return v_int(c >= 0);
        default: break;
        }
    }
    long long x = a.type == VAL_STR ? atol(a.s) : a.i;
    long long y = b.type == VAL_STR ? atol(b.s) : b.i;
    switch (op) {
    case OP_ADD: return v_int(x + y);
    case OP_SUB: return v_int(x - y);
    case OP_MUL: return v_int(x * y);
    case OP_DIV:
        if (y == 0) { lang_fail(l, line, "division by zero"); return v_int(0); }
        return v_int(x / y);
    case OP_MOD:
        if (y == 0) { lang_fail(l, line, "modulo by zero"); return v_int(0); }
        return v_int(x % y);
    case OP_EQ: return v_int(x == y);
    case OP_NE: return v_int(x != y);
    case OP_LT: return v_int(x < y);
    case OP_LE: return v_int(x <= y);
    case OP_GT: return v_int(x > y);
    case OP_GE: return v_int(x >= y);
    default: return v_int(0);
    }
}

static long long make_int(Lang *l, Value v, int line) {
    if (v.type == VAL_STR) return atol(v.s ? v.s : "");
    (void)l; (void)line;
    return v.i;
}

static Value eval_expr(Lang *l, Node *n, int cur_frame) {
    if (!n || l->failed) return v_int(0);
    switch (n->kind) {
    case E_NUM: return v_int(n->val);
    case E_STR: return v_str(n->sval);
    case E_VAR: {
        Var *v = find_var(l, cur_frame, n->name, NULL);
        if (!v) {
            char msg[96]; snprintf(msg, sizeof(msg), "undeclared variable '%s'", n->name);
            lang_fail(l, n->line, msg);
            return v_int(0);
        }
        return v->type == VAL_STR ? v_str(v->s ? v->s : (char *)"") : v_int(v->i);
    }
    case E_BIN: {
        int op = n->op;
        Value a = eval_expr(l, n->a, cur_frame);
        if (l->failed) return v_int(0);
        if (op == OP_AND && !truth(a)) return v_int(0);
        if (op == OP_OR && truth(a)) return v_int(1);
        Value b = eval_expr(l, n->b, cur_frame);
        if (l->failed) return v_int(0);
        return apply_binop(l, op, a, b, n->line);
    }
    case E_UNARY: {
        Value a = eval_expr(l, n->a, cur_frame);
        if (l->failed) return v_int(0);
        if (n->op == '!') return v_int(!truth(a));
        long long x = make_int(l, a, n->line);
        return v_int(n->op == '-' ? -x : x);
    }
    case E_INCDEC: {
        if (n->a->kind != E_VAR) { lang_fail(l, n->line, "++/-- needs a variable"); return v_int(0); }
        Var *v = find_var(l, cur_frame, n->a->name, NULL);
        if (!v) { lang_fail(l, n->line, "++/-- on undeclared variable"); return v_int(0); }
        long long old = v->i;
        v->i += n->op;
        return v_int(n->flags == 1 ? old : v->i);
    }
    case E_ASSIGN: {
        if (n->a->kind != E_VAR) { lang_fail(l, n->line, "left side of assignment must be a variable"); return v_int(0); }
        Var *v = find_var(l, cur_frame, n->a->name, NULL);
        if (!v && l->implicit_vars) {
            v = define_var(l, cur_frame, n->a->name, VAL_INT, n->line);
            if (!v) return v_int(0);
            v->i = 0;
        }
        if (!v) {
            char msg[96]; snprintf(msg, sizeof(msg), "assignment to undeclared variable '%s'", n->a->name);
            lang_fail(l, n->line, msg);
            return v_int(0);
        }
        Value rhs = eval_expr(l, n->b, cur_frame);
        if (l->failed) return v_int(0);
        Value res;
        if (n->op == 0) {
            res = rhs;
        } else {
            Value old = v->type == VAL_STR ? v_str(v->s ? v->s : (char *)"") : v_int(v->i);
            res = apply_binop(l, n->op, old, rhs, n->line);
        }
        if (l->failed) return v_int(0);
        if (res.type == VAL_STR) {
            v->type = VAL_STR; v->s = res.s; v->i = 0;
        } else {
            v->type = VAL_INT; v->i = res.i; v->s = NULL;
        }
        return res;
    }
    case E_CALL:
        return eval_call(l, n, cur_frame);
    default:
        return v_int(0);
    }
}

static const char *flow_name(int flow) {
    switch (flow) { case 0: return "normal"; case 1: return "return"; case 2: return "break"; case 3: return "continue"; default: return "?"; }
}

static int exec_stmt(Lang *l, Node *n, int cur_frame, int *flow, Value *ret) {
    if (!n || l->failed || *flow == 1) return 0;
    l->steps++;
    if (l->steps > LANG_STEPS) { lang_fail(l, n->line, "execution step limit reached (possible infinite loop)"); return -1; }
    if (l->trace && l->trace_count < 400) {
        static const char *kn[] = { "?", "block", "var", "expr", "if", "while", "for", "return", "break", "continue", "empty" };
        int k = (n->kind >= 1 && n->kind <= 10) ? n->kind : 0;
        term_printf("\033[90m[debug %s line %d]\033[0m\n", kn[k], n->line);
        l->trace_count++;
    }

    switch (n->kind) {
    case N_EMPTY: return 0;
    case N_BLOCK: {
        int nf = push_frame(l, cur_frame, n->line);
        if (nf < 0) return -1;
        for (Node *s = n->a; s && !l->failed; s = s->next) {
            exec_stmt(l, s, nf, flow, ret);
            if (*flow == 1 || *flow == 2 || *flow == 3) break;
        }
        l->nframes = nf;
        return 0;
    }
    case N_VARDECL: {
        Node *d = n;
        while (d) {
            Value init = d->a ? eval_expr(l, d->a, cur_frame) : (d->flags == VAL_STR ? v_str(sp_dup(l, "", d->line)) : v_int(0));
            if (l->failed) return -1;
            Var *v = define_var(l, cur_frame, d->name, d->flags, d->line);
            if (!v) return -1;
            v->type = d->flags;
            if (d->flags == VAL_STR) { v->s = init.type == VAL_STR ? init.s : v_to_str(l, init, d->line); }
            else { v->i = make_int(l, init, d->line); v->s = NULL; }
            d = d->decl_next;
        }
        return 0;
    }
    case N_EXPR:
        (void)eval_expr(l, n->a, cur_frame);
        return 0;
    case N_IF: {
        Value c = eval_expr(l, n->a, cur_frame);
        if (l->failed) return -1;
        if (truth(c)) return exec_stmt(l, n->b, cur_frame, flow, ret);
        if (n->c) return exec_stmt(l, n->c, cur_frame, flow, ret);
        return 0;
    }
    case N_WHILE:
        for (;;) {
            Value c = eval_expr(l, n->a, cur_frame);
            if (l->failed) return -1;
            if (!truth(c)) break;
            exec_stmt(l, n->b, cur_frame, flow, ret);
            if (l->failed) return -1;
            if (*flow == 2) { *flow = 0; break; }
            if (*flow == 3) { *flow = 0; continue; }
            if (*flow == 1) break;
        }
        return 0;
    case N_FOR: {
        int nf = push_frame(l, cur_frame, n->line);
        if (nf < 0) return -1;
        int local_flow = 0;
        if (n->a) {
            for (Node *s = n->a; s && !l->failed; s = s->decl_next) exec_stmt(l, s, nf, &local_flow, ret);
        }
        for (;;) {
            if (l->failed) break;
            if (n->b) {
                Value c = eval_expr(l, n->b, nf);
                if (l->failed) break;
                if (!truth(c)) break;
            }
            exec_stmt(l, n->d, nf, flow, ret);
            if (l->failed || *flow == 1) break;
            if (*flow == 2) { *flow = 0; break; }
            if (*flow == 3) *flow = 0;
            if (n->c) (void)eval_expr(l, n->c, nf);
        }
        l->nframes = nf;
        return l->failed ? -1 : 0;
    }
    case N_RETURN:
        if (n->a) *ret = eval_expr(l, n->a, cur_frame);
        else *ret = v_int(0);
        *flow = 1;
        return 0;
    case N_BREAK: *flow = 2; return 0;
    case N_CONTINUE: *flow = 3; return 0;
    default: return 0;
    }
}

static Value call_function(Lang *l, Func *f, Value *args, int argc, int line) {
    if (strcmp(f->name, "main") == 0 || strcmp(f->name, "Main") == 0) l->main_called = 1;
    int before = l->nframes;
    int nf = push_frame(l, 0, line);
    if (nf < 0) return v_int(0);
    for (int i = 0; i < f->nparams; i++) {
        Var *v = define_var(l, nf, f->pname[i], f->ptype[i], line);
        if (!v) { l->nframes = before; return v_int(0); }
        if (i < argc) {
            if (f->ptype[i] == VAL_STR) { v->s = args[i].type == VAL_STR ? args[i].s : v_to_str(l, args[i], line); v->i = 0; }
            else { v->i = make_int(l, args[i], line); v->s = NULL; }
        } else {
            if (f->ptype[i] == VAL_STR) v->s = sp_dup(l, "", line);
            else v->i = 0;
        }
    }
    int flow = 0;
    Value ret = f->ptype[0] == VAL_STR ? v_str(sp_dup(l, "", line)) : v_int(0);
    int body_flow = 0;
    exec_stmt(l, f->body, nf, &body_flow, &ret);
    (void)flow;
    if (ret.type == VAL_INT && !l->failed && f->name[0] && ret.i == 0) {

    }
    l->nframes = before;
    return ret;
}

int lang_run_source(const char *lang, const char *source, int trace, int argc, char **argv, char *err, size_t errsz) {
    (void)argv;
    L = &G;
    Lang *l = L;
    memset(l, 0, sizeof(*l));
    l->trace = trace;
    l->implicit_vars = (strcmp(lang, "py") == 0);
    l->err_line = 0;
    strcpy(l->err_msg, "");

    if (!source) { if (err && errsz) snprintf(err, errsz, "no source"); return -1; }
    if (strlen(source) > sizeof(src_buf) - 1) { if (err && errsz) snprintf(err, errsz, "source file is too large (limit %u bytes)", (unsigned)(sizeof(src_buf) - 1)); return -1; }
    int tr = 0;
    if (strcmp(lang, "py") == 0) tr = translate_python(source, py_buf, sizeof(py_buf), err, errsz);
    else tr = translate_generic(lang, source, pre_buf, sizeof(pre_buf), err, errsz);
    if (tr != 0) return -1;
    const char *translated = (strcmp(lang, "py") == 0) ? py_buf : pre_buf;
    if (lex_source(l, translated) != 0) goto failed;
    Node *top = parse_program(l);
    if (l->failed) goto failed;
    l->nframes = 1;
    memset(&l->frames[0], 0, sizeof(l->frames[0]));
    l->frames[0].parent = -1;

    int flow = 0;
    Value ret = v_int(0);
    for (Node *s = top; s && !l->failed; s = s->next) {
        exec_stmt(l, s, 0, &flow, &ret);
        if (flow == 1 || flow == 2 || flow == 3) break;
    }
    if (l->failed) goto failed;
    Func *mainf = find_func(l, "main");
    if (!mainf) mainf = find_func(l, "Main");
    if (mainf && !l->main_called) {
        Value args[LANG_PARAMS];
        memset(args, 0, sizeof(args));
        for (int i = 0; i < mainf->nparams; i++) args[i] = mainf->ptype[i] == VAL_STR ? v_str(sp_dup(l, "", mainf->line)) : v_int(0);
        ret = call_function(l, mainf, args, mainf->nparams, mainf->line);
    }
    if (l->failed) goto failed;
    (void)argc;
    return ret.type == VAL_INT ? (int)ret.i : 0;

failed:
    if (err && errsz) snprintf(err, errsz, "line %d: %s", l->err_line ? l->err_line : 1, l->err_msg[0] ? l->err_msg : "error");
    return -1;
}

const char *lang_from_ext(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot) return "px";
    if (strcasecmp(dot, ".c") == 0 || strcasecmp(dot, ".h") == 0) return "c";
    if (strcasecmp(dot, ".cpp") == 0 || strcasecmp(dot, ".cc") == 0 || strcasecmp(dot, ".cxx") == 0 || strcasecmp(dot, ".hpp") == 0) return "cpp";
    if (strcasecmp(dot, ".cs") == 0) return "csharp";
    if (strcasecmp(dot, ".py") == 0) return "py";
    return "px";
}

int lang_run_file(const char *path, const char *forced_lang, int trace, int *exit_code, char *err, size_t errsz) {
    int n = fs_read_file(path, src_buf, sizeof(src_buf) - 1, 0);
    if (n < 0) { snprintf(err, errsz, "%s: cannot read file", path); return -1; }
    src_buf[n] = 0;
    const char *lang = forced_lang ? forced_lang : lang_from_ext(path);
    if (strcmp(lang, "px") == 0) { snprintf(err, errsz, "%s: unknown language (use .c .cpp .cs .py)", path); return -1; }
    int code = lang_run_source(lang, src_buf, trace, 0, NULL, err, errsz);
    if (exit_code) *exit_code = code;
    return code < 0 ? -1 : 0;
}
