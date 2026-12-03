#include "parce_toml.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct toml_entry_t {
	char *key;
	toml_datum_t val;
	struct toml_entry_t *next;
} toml_entry_t;

typedef struct toml_str_t {
	char *str;
	struct toml_str_t *next;
} toml_str_t;

typedef struct toml_doc_t {
	toml_entry_t *entries;
	toml_str_t *strings;
} toml_doc_t;

static char *doc_strdup_len(toml_doc_t *doc, const char *s, size_t len) {
	if (!doc || !s)
		return NULL;

	for (toml_str_t *it = doc->strings; it; it = it->next) {
		if (strlen(it->str) == len && memcmp(it->str, s, len) == 0)
			return it->str;
	}

	char *copy = malloc(len + 1);
	toml_str_t *node = malloc(sizeof(*node));
	if (!copy || !node) {
		free(copy);
		free(node);
		return NULL;
	}
	memcpy(copy, s, len);
	copy[len] = '\0';

	node->str = copy;
	node->next = doc->strings;
	doc->strings = node;
	return copy;
}

static char *doc_strdup(toml_doc_t *doc, const char *s) {
	return s ? doc_strdup_len(doc, s, strlen(s)) : NULL;
}

static char *trim(char *s) {
	while (isspace((unsigned char)*s))
		s++;
	if (!*s)
		return s;
	char *end = s + strlen(s) - 1;
	while (end > s && isspace((unsigned char)*end))
		end--;
	end[1] = '\0';
	return s;
}

static bool strip_underscores(const char *src, char *dst, size_t dst_sz) {
	size_t j = 0;
	bool prev_underscore = false;
	for (size_t i = 0; src[i]; i++) {
		if (src[i] == '_') {
			if (i == 0 || !src[i + 1] || prev_underscore)
				return false;
			prev_underscore = true;
			continue;
		}
		prev_underscore = false;
		if (j + 1 >= dst_sz)
			return false;
		dst[j++] = src[i];
	}
	dst[j] = '\0';
	return j > 0;
}

static bool parse_quoted_string(toml_doc_t *doc, const char *s, size_t len, toml_datum_t *out) {
	char q = s[0];
	if (len < 2 || s[len - 1] != q)
		return false;

	if (q == '\'') {
		for (size_t i = 1; i + 1 < len; i++) {
			if (s[i] == '\'')
				return false;
		}
		char *str = doc_strdup_len(doc, s + 1, len - 2);
		if (!str)
			return false;
		out->type = TOML_STRING;
		out->u.s = str;
		return true;
	}

	char *tmp = malloc(len - 1);
	if (!tmp)
		return false;

	size_t j = 0;
	for (size_t i = 1; i + 1 < len; i++) {
		if (s[i] == '"') {
			free(tmp);
			return false;
		}
		if (s[i] == '\\') {
			i++;
			if (i + 1 >= len) {
				free(tmp);
				return false;
			}
			switch (s[i]) {
			case '"':  tmp[j++] = '"';  break;
			case '\\': tmp[j++] = '\\'; break;
			case '/':  tmp[j++] = '/';  break;
			case 'b':  tmp[j++] = '\b'; break;
			case 'f':  tmp[j++] = '\f'; break;
			case 'n':  tmp[j++] = '\n'; break;
			case 'r':  tmp[j++] = '\r'; break;
			case 't':  tmp[j++] = '\t'; break;
			default:
				free(tmp);
				return false;
			}
		} else {
			tmp[j++] = s[i];
		}
	}

	char *str = doc_strdup_len(doc, tmp, j);
	free(tmp);
	if (!str)
		return false;

	out->type = TOML_STRING;
	out->u.s = str;
	return true;
}

static bool parse_number(const char *s, toml_datum_t *out) {
	char clean[128];
	if (!strip_underscores(s, clean, sizeof(clean)))
		return false;

	const char *p = clean;
	int sign = 1;
	if (*p == '+' || *p == '-') {
		if (*p == '-')
			sign = -1;
		p++;
	}
	if (!*p)
		return false;

	int base = 10;
	bool has_radix_prefix = false;
	if (p[0] == '0' && p[1]) {
		if (p[1] == 'x' || p[1] == 'X') {
			if (sign < 0)
				return false;
			base = 16;
			has_radix_prefix = true;
			p += 2;
		} else if (p[1] == 'o' || p[1] == 'O') {
			if (sign < 0)
				return false;
			base = 8;
			has_radix_prefix = true;
			p += 2;
		} else if (p[1] == 'b' || p[1] == 'B') {
			if (sign < 0)
				return false;
			base = 2;
			has_radix_prefix = true;
			p += 2;
		}
	}

	bool looks_float = !has_radix_prefix && (
		strchr(p, '.') != NULL ||
		strchr(p, 'e') != NULL ||
		strchr(p, 'E') != NULL ||
		strcmp(p, "inf") == 0 ||
		strcmp(p, "nan") == 0
	);

	if (!looks_float) {
		if (!*p)
			return false;
		errno = 0;
		char *end = NULL;
		long long mag = strtoll(has_radix_prefix ? p : clean, &end, base);
		if (errno == 0 && end && *end == '\0') {
			out->type = TOML_INT64;
			out->u.int64 = (int64_t)mag;
			return true;
		}
		return false;
	}

	errno = 0;
	char *end = NULL;
	double fval = strtod(clean, &end);
	if (errno == ERANGE || !end || *end != '\0')
		return false;

	out->type = TOML_FP64;
	out->u.fp64 = fval;
	return true;
}

static bool parse_val(toml_doc_t *doc, const char *s, toml_datum_t *out) {
	*out = (toml_datum_t){0};
	if (!s || !*s)
		return false;

	size_t len = strlen(s);
	if (s[0] == '"' || s[0] == '\'')
		return parse_quoted_string(doc, s, len, out);

	if (strcmp(s, "true") == 0 || strcmp(s, "false") == 0) {
		out->type = TOML_BOOLEAN;
		out->u.boolean = (s[0] == 't');
		return true;
	}

	return parse_number(s, out);
}

static bool add_entry(toml_doc_t *doc, const char *key, toml_datum_t val) {
	for (toml_entry_t *e = doc->entries; e; e = e->next) {
		if (strcmp(e->key, key) == 0) {
			e->val = val;
			return true;
		}
	}
	char *kcopy = doc_strdup(doc, key);
	if (!kcopy)
		return false;

	toml_entry_t *e = malloc(sizeof(*e));
	if (!e)
		return false;

	e->key = kcopy;
	e->val = val;
	e->next = doc->entries;
	doc->entries = e;
	return true;
}

static bool normalize_dotted_path(const char *raw, char *dst, size_t dst_sz) {
	size_t j = 0;
	const char *p = raw;
	while (*p) {
		while (isspace((unsigned char)*p))
			p++;
		if (!*p)
			break;
		if (*p == '.') {
			if (j == 0 || dst[j - 1] == '.')
				return false;
			if (j + 1 >= dst_sz)
				return false;
			dst[j++] = '.';
			p++;
			continue;
		}
		if (*p == '"' || *p == '\'') {
			char q = *p++;
			while (*p && *p != q) {
				if (q == '"' && *p == '\\' && p[1])
					p++;
				if (j + 1 >= dst_sz)
					return false;
				dst[j++] = *p++;
			}
			if (*p != q)
				return false;
			p++;
		} else {
			while (*p && !isspace((unsigned char)*p) && *p != '.') {
				if (j + 1 >= dst_sz)
					return false;
				dst[j++] = *p++;
			}
		}
	}
	if (j == 0 || dst[j - 1] == '.')
		return false;
	dst[j] = '\0';
	return true;
}

static bool parse_line(
	toml_doc_t *doc,
	char *line,
	int line_no,
	char *cur_sec,
	size_t sec_sz,
	char *errmsg,
	size_t errmsg_sz
) {
	char quote = 0;
	for (size_t i = 0; line[i]; i++) {
		char c = line[i];
		if (!quote) {
			if (c == '"' || c == '\'') {
				quote = c;
			} else if (c == '#') {
				line[i] = '\0';
				break;
			}
		} else {
			if (quote == '"' && c == '\\' && line[i + 1]) {
				i++;
				continue;
			}
			if (c == quote)
				quote = 0;
		}
	}

	if (quote != 0) {
		snprintf(errmsg, errmsg_sz, "line %d: unclosed string literal", line_no);
		return false;
	}

	char *p = trim(line);
	if (!*p)
		return true;

	if (*p == '[') {
		size_t len = strlen(p);
		if (len < 2 || p[len - 1] != ']') {
			snprintf(errmsg, errmsg_sz, "line %d: unclosed section header", line_no);
			return false;
		}
		p[len - 1] = '\0';
		p = trim(p + 1);

		size_t inner_len = strlen(p);
		if (inner_len >= 1 && p[0] == '[') {
			if (inner_len < 2 || p[inner_len - 1] != ']') {
				snprintf(errmsg, errmsg_sz, "line %d: malformed array-of-tables header", line_no);
				return false;
			}
			p[inner_len - 1] = '\0';
			p = trim(p + 1);
		}

		if (!normalize_dotted_path(p, cur_sec, sec_sz)) {
			snprintf(errmsg, errmsg_sz, "line %d: invalid section name", line_no);
			return false;
		}
		return true;
	}

	char *eq = NULL;
	quote = 0;
	for (char *s = p; *s; s++) {
		if (!quote) {
			if (*s == '"' || *s == '\'') {
				quote = *s;
			} else if (*s == '=') {
				eq = s;
				break;
			}
		} else {
			if (quote == '"' && *s == '\\' && s[1]) {
				s++;
				continue;
			}
			if (*s == quote)
				quote = 0;
		}
	}

	if (!eq) {
		snprintf(errmsg, errmsg_sz, "line %d: expected '=' in key-value pair", line_no);
		return false;
	}

	*eq = '\0';
	char *raw_k = trim(p);
	char *raw_v = trim(eq + 1);
	if (!*raw_k) {
		snprintf(errmsg, errmsg_sz, "line %d: empty key", line_no);
		return false;
	}
	if (!*raw_v) {
		snprintf(errmsg, errmsg_sz, "line %d: missing value for key '%s'", line_no, raw_k);
		return false;
	}

	char norm_k[256];
	if (!normalize_dotted_path(raw_k, norm_k, sizeof(norm_k))) {
		snprintf(errmsg, errmsg_sz, "line %d: invalid key '%s'", line_no, raw_k);
		return false;
	}

	char full_key[512];
	int written = cur_sec[0]
		? snprintf(full_key, sizeof(full_key), "%s.%s", cur_sec, norm_k)
		: snprintf(full_key, sizeof(full_key), "%s", norm_k);
	if (written < 0 || (size_t)written >= sizeof(full_key)) {
		snprintf(errmsg, errmsg_sz, "line %d: key path too long", line_no);
		return false;
	}

	toml_datum_t val = {0};
	if (!parse_val(doc, raw_v, &val)) {
		snprintf(errmsg, errmsg_sz, "line %d: invalid value '%s' for key '%s'", line_no, raw_v, full_key);
		return false;
	}

	if (!add_entry(doc, full_key, val)) {
		snprintf(errmsg, errmsg_sz, "line %d: out of memory", line_no);
		return false;
	}
	return true;
}

static void doc_destroy(toml_doc_t *doc) {
	if (!doc)
		return;
	toml_entry_t *e = doc->entries;
	while (e) {
		toml_entry_t *next = e->next;
		free(e);
		e = next;
	}
	toml_str_t *s = doc->strings;
	while (s) {
		toml_str_t *next = s->next;
		free(s->str);
		free(s);
		s = next;
	}
	free(doc);
}

toml_result_t toml_parse(const char *src, int len) {
	toml_result_t res = {0};
	if (!src) {
		snprintf(res.errmsg, sizeof(res.errmsg), "source is NULL");
		return res;
	}

	toml_doc_t *doc = calloc(1, sizeof(*doc));
	if (!doc) {
		snprintf(res.errmsg, sizeof(res.errmsg), "out of memory");
		return res;
	}

	size_t n = (len >= 0) ? (size_t)len : strlen(src);
	size_t pos = 0;
	int line_no = 0;
	char cur_sec[256] = "";
	char stack_buf[1024];

	while (pos < n) {
		size_t start = pos;
		while (pos < n && src[pos] != '\n' && src[pos] != '\r')
			pos++;
		size_t l = pos - start;
		if (pos < n && src[pos] == '\r' && pos + 1 < n && src[pos + 1] == '\n')
			pos += 2;
		else if (pos < n)
			pos++;

		line_no++;

		char *line_buf = stack_buf;
		if (l >= sizeof(stack_buf)) {
			line_buf = malloc(l + 1);
			if (!line_buf) {
				snprintf(res.errmsg, sizeof(res.errmsg), "line %d: out of memory", line_no);
				doc_destroy(doc);
				return res;
			}
		}
		memcpy(line_buf, src + start, l);
		line_buf[l] = '\0';

		bool ok = parse_line(doc, line_buf, line_no, cur_sec, sizeof(cur_sec), res.errmsg, sizeof(res.errmsg));
		if (line_buf != stack_buf)
			free(line_buf);

		if (!ok) {
			doc_destroy(doc);
			return res;
		}
	}

	res.ok = true;
	res.__internal = doc;
	res.toptab.type = TOML_TABLE;
	res.toptab.__internal = doc;
	return res;
}

toml_result_t toml_parse_file(FILE *fp) {
	toml_result_t res = {0};
	if (!fp) {
		snprintf(res.errmsg, sizeof(res.errmsg), "FILE pointer is NULL");
		return res;
	}

	size_t cap = 4096;
	size_t len = 0;
	char *buf = malloc(cap);
	if (!buf) {
		snprintf(res.errmsg, sizeof(res.errmsg), "out of memory");
		return res;
	}

	for (;;) {
		if (len + 1 >= cap) {
			size_t new_cap = cap * 2;
			char *grown = realloc(buf, new_cap);
			if (!grown) {
				free(buf);
				snprintf(res.errmsg, sizeof(res.errmsg), "out of memory");
				return res;
			}
			buf = grown;
			cap = new_cap;
		}
		size_t got = fread(buf + len, 1, cap - 1 - len, fp);
		len += got;
		if (got == 0) {
			if (ferror(fp)) {
				free(buf);
				snprintf(res.errmsg, sizeof(res.errmsg), "I/O read error");
				return res;
			}
			break;
		}
	}

	buf[len] = '\0';
	if (len > (size_t)INT_MAX) {
		free(buf);
		snprintf(res.errmsg, sizeof(res.errmsg), "file too large");
		return res;
	}

	res = toml_parse(buf, (int)len);
	free(buf);
	return res;
}

toml_result_t toml_parse_file_ex(const char *fname) {
	toml_result_t res = {0};
	if (!fname) {
		snprintf(res.errmsg, sizeof(res.errmsg), "filename is NULL");
		return res;
	}
	FILE *fp = fopen(fname, "rb");
	if (!fp) {
		snprintf(res.errmsg, sizeof(res.errmsg), "cannot open \"%s\": %s", fname, strerror(errno));
		return res;
	}
	res = toml_parse_file(fp);
	fclose(fp);
	return res;
}

void toml_free(toml_result_t result) {
	doc_destroy((toml_doc_t *)result.__internal);
}

toml_datum_t toml_get(toml_datum_t table, const char *key) {
	toml_datum_t res = {0};
	toml_doc_t *doc = (toml_doc_t *)table.__internal;
	if (!doc || table.type != TOML_TABLE || !key || !*key)
		return res;

	char full[512];
	int written = (table.source && table.source[0])
		? snprintf(full, sizeof(full), "%s.%s", table.source, key)
		: snprintf(full, sizeof(full), "%s", key);
	if (written < 0 || (size_t)written >= sizeof(full))
		return res;

	for (toml_entry_t *e = doc->entries; e; e = e->next) {
		if (strcmp(e->key, full) == 0)
			return e->val;
	}

	size_t flen = (size_t)written;
	for (toml_entry_t *e = doc->entries; e; e = e->next) {
		if (strncmp(e->key, full, flen) == 0 && e->key[flen] == '.') {
			char *src = doc_strdup_len(doc, full, flen);
			if (!src)
				return res;
			res.type = TOML_TABLE;
			res.__internal = doc;
			res.source = src;
			return res;
		}
	}
	return res;
}

toml_datum_t toml_seek(toml_datum_t table, const char *keyseq) {
	return toml_get(table, keyseq);
}
