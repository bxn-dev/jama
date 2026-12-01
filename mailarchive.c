#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SUBJECT, FROM, DATE, ID, REFERENCES, REPLY, TYPE, ENCODING, DISPOSITION, HEADERS };
static const char *names[] = {
	"subject", "from", "date", "message-id", "references", "in-reply-to",
	"content-type", "content-transfer-encoding", "content-disposition"
};

struct text {
	char *s;
	size_t n, cap;
};

struct mail {
	char *path, *h[HEADERS], *anchor;
	size_t parent, child, next, seen;
};

struct key {
	char *id;
	size_t mail;
};

static void
die(const char *s)
{
	fprintf(stderr, "mailarchive: %s\n", s);
	exit(EXIT_FAILURE);
}

static void *
grow(void *p, size_t *cap, size_t size)
{
	if (*cap > (size_t)-1 / size / 2)
		die("input too large");
	*cap = *cap ? *cap * 2 : 16;
	p = realloc(p, *cap * size);
	if (!p)
		die("out of memory");
	return p;
}

static void
add(struct text *t, int c)
{
	if (t->n == t->cap)
		t->s = grow(t->s, &t->cap, 1);
	t->s[t->n++] = (char)c;
}

static int
byte(FILE *f, long *left)
{
	if (*left == 0)
		return EOF;
	if (*left > 0)
		--*left;
	return getc(f);
}

static int
line(FILE *f, struct text *t, long *left)
{
	int c;

	t->n = 0;
	while ((c = byte(f, left)) != EOF && c != '\n')
		add(t, c);
	if (ferror(f))
		die("read failed");
	if (c == EOF && !t->n)
		return 0;
	add(t, '\0');
	return 1;
}

static int
equal(const char *s, size_t n, const char *lower)
{
	size_t i;
	int c;

	if (n != strlen(lower))
		return 0;
	for (i = 0; i < n; i++) {
		c = (unsigned char)s[i];
		if (c >= 'A' && c <= 'Z')
			c += 'a' - 'A';
		if (c != lower[i])
			return 0;
	}
	return 1;
}

static void
headers(FILE *f, char **h, long left)
{
	struct text buf = {0}, v[HEADERS] = {{0}};
	char *s, *end;
	int k = HEADERS, i;

	while (line(f, &buf, &left)) {
		s = buf.s;
		if (memchr(s, 0, buf.n - 1))
			die("NUL in mail header");
		end = s + buf.n - 1;
		if (end > s && end[-1] == '\r')
			*--end = '\0';
		if (!*s)
			break;
		if (*s != ' ' && *s != '\t') {
			k = HEADERS;
			end = strchr(s, ':');
			if (!end)
				continue;
			for (i = 0; i < HEADERS; i++)
				if (!v[i].n && equal(s, (size_t)(end - s), names[i])) {
					k = i;
					break;
				}
			s = end + 1;
		} else if (k != HEADERS)
			add(&v[k], ' ');
		if (k != HEADERS) {
			s += strspn(s, " \t");
			while (*s)
				add(&v[k], (unsigned char)*s++);
			if (!v[k].n)
				add(&v[k], ' ');
		}
	}
	free(buf.s);
	for (i = 0; i < HEADERS; i++) {
		if (v[i].n)
			add(&v[i], '\0');
		h[i] = v[i].s;
	}
}

static FILE *
openmail(const char *path, char **h)
{
	FILE *f = fopen(path, "rb");

	if (!f)
		die(path);
	headers(f, h, -1);
	return f;
}

static void
freeheaders(char **h)
{
	int i;

	for (i = 0; i < HEADERS; i++)
		free(h[i]);
}

static char *
id(char **p)
{
	char *s, *end;

	while ((s = strchr(*p, '<'))) {
		end = s + 1 + strcspn(s + 1, "<> \t");
		*p = end;
		if (*end == '>') {
			*end = '\0';
			*p = end + 1;
			if (end > s + 1)
				return s + 1;
		}
	}
	return NULL;
}

static int
byid(const void *a, const void *b)
{
	const struct key *x = a, *y = b;
	int cmp = strcmp(x->id, y->id);

	return cmp ? cmp : (x->mail > y->mail) - (x->mail < y->mail);
}

static size_t
parent(char *refs, const struct key *keys, size_t n, size_t self)
{
	size_t lo, hi, mid, p = 0;
	char *s;

	while (refs && (s = id(&refs))) {
		lo = 0;
		hi = n;
		while (lo < hi) {
			mid = lo + (hi - lo) / 2;
			if (strcmp(keys[mid].id, s) < 0)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo < n && keys[lo].mail != self && !strcmp(keys[lo].id, s))
			p = keys[lo].mail;
	}
	return p;
}

static void
thread(struct mail *m, size_t n)
{
	struct key *keys = calloc(n, sizeof *keys);
	char *s, *p;
	size_t i, j, k = 0;

	if (!keys)
		die("out of memory");
	for (i = 1; i < n; i++)
		if ((p = m[i].h[ID]) && (s = id(&p)))
			keys[k++] = (struct key){s, i};
	qsort(keys, k, sizeof *keys, byid);
	for (i = 0; i < k; i++)
		if (!i || strcmp(keys[i - 1].id, keys[i].id))
			m[keys[i].mail].anchor = keys[i].id;
	/* shortcut: link only archived ancestors; add ghost nodes to group orphan replies. */
	for (i = 1; i < n; i++) {
		m[i].parent = parent(m[i].h[REFERENCES], keys, k, i);
		if (!m[i].parent)
			m[i].parent = parent(m[i].h[REPLY], keys, k, i);
	}
	free(keys);
	for (i = 1; i < n; i++)
		for (j = i; j && !m[j].seen; j = m[j].parent) {
			m[j].seen = i;
			if (m[m[j].parent].seen == i)
				m[j].parent = 0;
		}
	for (i = n - 1; i; i--) {
		j = m[i].parent;
		m[i].next = m[j].child;
		m[j].child = i;
	}
}

static size_t
next(struct mail *m, size_t i, size_t *depth)
{
	if (m[i].child) {
		++*depth;
		return m[i].child;
	}
	while (m[i].parent && !m[i].next) {
		assert(*depth);
		--*depth;
		i = m[i].parent;
	}
	return m[i].next;
}

static void
escape(int c)
{
	switch (c) {
	case '&': fputs("&amp;", stdout); break;
	case '<': fputs("&lt;", stdout); break;
	case '>': fputs("&gt;", stdout); break;
	default:
		if (c >= ' ' || c == '\n' || c == '\r' || c == '\t')
			putchar(c);
	}
}

static void
text(const char *s)
{
	while (s && *s)
		escape((unsigned char)*s++);
}

static int
token(const char *s, const char *lower)
{
	if (!s)
		return 0;
	s += strspn(s, " \t");
	return equal(s, strcspn(s, "; \t"), lower);
}

static int
parameter(const char *s, const char *name, char *out, size_t cap)
{
	size_t n, len;
	int quoted, match;

	while (s && (s = strchr(s, ';'))) {
		s += 1 + strspn(s + 1, " \t");
		n = strcspn(s, "=; \t");
		match = equal(s, n, name);
		s += n;
		s += strspn(s, " \t");
		if (*s != '=')
			continue;
		s += 1 + strspn(s + 1, " \t");
		quoted = *s == '"';
		s += quoted;
		len = 0;
		while (*s && (quoted ? *s != '"' : !strchr("; \t", *s))) {
			if (quoted && *s == '\\' && s[1])
				s++;
			if (match && len + 1 < cap)
				out[len] = *s;
			len++;
			s++;
		}
		if (match) {
			if (len >= cap || (quoted && !*s))
				return -1;
			out[len] = '\0';
			return 1;
		}
	}
	return 0;
}

static long
position(FILE *f)
{
	long pos = ftell(f);

	if (pos < 0)
		die("cannot locate MIME part");
	return pos;
}

static void
seek(FILE *f, long pos)
{
	if (fseek(f, pos, SEEK_SET))
		die("cannot seek to MIME part");
}

static int
boundary(FILE *f, long end, const char *mark, long *at)
{
	int c, closed;
	const char *s;
	long left = end < 0 ? -1 : end - position(f);

	do {
		*at = position(f);
		s = mark;
		c = byte(f, &left);
		while (*s && c == (unsigned char)*s) {
			s++;
			c = byte(f, &left);
		}
		if (!*s) {
			closed = c == '-';
			if (closed)
				c = byte(f, &left);
			if (!closed || c == '-') {
				if (closed)
					c = byte(f, &left);
				while (c == ' ' || c == '\t' || c == '\r')
					c = byte(f, &left);
				if (c == '\n' || c == EOF)
					return closed ? -1 : 1;
			}
		}
		while (c != '\n' && c != EOF)
			c = byte(f, &left);
	} while (c != EOF);
	return 0;
}

static int
hex(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

static void
decoded(int c, int latin1)
{
	if (latin1 && c >= 128) {
		putchar(192 | (c >> 6));
		putchar(128 | (c & 63));
	} else
		escape(c);
}

static int
body(FILE *f, char **h, long end, unsigned depth)
{
	static const char b64[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char mark[73] = "--", charset[32], *part[HEADERS];
	const char *enc = h[ENCODING], *type = h[TYPE], *p;
	long start, stop, resume, left;
	int c, a, b, latin1, found;
	unsigned bits = 0, v = 0;

	if (h[DISPOSITION] && !token(h[DISPOSITION], "inline"))
		return 0;
	/* shortcut: limit multipart nesting to 16 levels to bound stack use. */
	if (type && depth < 16 && (token(type, "multipart/alternative") ||
	    token(type, "multipart/mixed") || token(type, "multipart/signed") ||
	    token(type, "multipart/related"))) {
		if (parameter(type, "boundary", mark + 2, sizeof mark - 2) != 1 ||
		    !mark[2])
			return 0;
		c = boundary(f, end, mark, &stop);
		while (c == 1) {
			start = position(f);
			c = boundary(f, end, mark, &stop);
			resume = position(f);
			if (stop <= start)
				break;
			seek(f, start);
			headers(f, part, stop - start);
			found = body(f, part, stop, depth + 1);
			freeheaders(part);
			if (found)
				return 1;
			seek(f, resume);
		}
		return 0;
	}
	if (type && !token(type, "text/plain"))
		return 0;
	if (enc && !token(enc, "base64") && !token(enc, "quoted-printable") &&
	    !token(enc, "7bit") && !token(enc, "8bit"))
		return 0;
	c = parameter(type, "charset", charset, sizeof charset);
	latin1 = c == 1 && token(charset, "iso-8859-1");
	if (c && (c < 0 || (!latin1 && !token(charset, "utf-8") &&
	    !token(charset, "us-ascii"))))
		return 0;
	left = end < 0 ? -1 : end - position(f);
	fputs("<pre>\n", stdout);
	if (token(enc, "base64")) {
		while ((c = byte(f, &left)) != EOF && c != '=') {
			if (!c || !(p = strchr(b64, c)))
				continue;
			v = (v << 6) | (unsigned)(p - b64);
			bits += 6;
			if (bits >= 8) {
				bits -= 8;
				decoded((int)((v >> bits) & 255), latin1);
			}
		}
	} else if (token(enc, "quoted-printable")) {
		c = byte(f, &left);
		while (c != EOF) {
			if (c == '=') {
				a = byte(f, &left);
				b = (a == '\r' || hex(a) >= 0) ? byte(f, &left) : EOF;
				if (hex(a) >= 0 && hex(b) >= 0)
					decoded(16 * hex(a) + hex(b), latin1);
				else if (a != '\n' && !(a == '\r' && b == '\n')) {
					escape('=');
					if (a != EOF)
						decoded(a, latin1);
					c = b != EOF ? b : byte(f, &left);
					continue;
				}
			} else
				decoded(c, latin1);
			c = byte(f, &left);
		}
	} else
		while ((c = byte(f, &left)) != EOF)
			decoded(c, latin1);
	puts("</pre>");
	return 1;
}

static const char *
subject(struct mail *m)
{
	const char *s = m->h[SUBJECT];

	/* shortcut: leave RFC 2047 words intact; decode when adding header charset support. */
	if (s)
		s += strspn(s, " \t");
	return s && *s ? s : "(No subject)";
}

static void
anchor(struct mail *m, size_t i, int prefix)
{
	const unsigned char *s = (const unsigned char *)m[i].anchor;

	putchar(prefix);
	/* shortcut: ID-less and duplicate messages have build-local anchors. */
	if (!s)
		printf("%zu", i);
	else {
		putchar('-');
		while (*s)
			printf("%02x", (unsigned)*s++);
	}
}

static void
render(struct mail *m)
{
	size_t i, depth = 0;
	char *h[HEADERS];
	FILE *f;

	puts("<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
	    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
	    "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; "
	    "style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">"
	    "<title>Mailing list archive</title><style>"
	    ":root{color-scheme:light dark}body{max-width:76ch;margin:2rem auto;"
	    "padding:0 1rem;font:1rem/1.5 system-ui,sans-serif;overflow-wrap:anywhere}"
	    "ul{list-style:none;padding:0}li{margin-inline-start:min(calc(var(--depth)*1ch),25%)}"
	    "article{border-top:1px solid;padding-block:1rem}pre{white-space:pre-wrap}"
	    "</style><main><h1>Mailing list archive</h1><h2 id=\"threads\">Threads</h2>");
	if (!m[0].child)
		puts("<p>No messages.</p>");
	else
		puts("<ul role=\"list\">");
	for (i = m[0].child; i; i = next(m, i, &depth)) {
		fputs("<li id=\"", stdout);
		anchor(m, i, 't');
		printf("\" style=\"--depth:%zu\">", depth);
		if (depth)
			fputs("<span aria-hidden=\"true\">&#8627; </span>", stdout);
		fputs("<a href=\"#", stdout);
		anchor(m, i, 'm');
		fputs("\">", stdout);
		text(subject(&m[i]));
		fputs("</a> ", stdout);
		text(m[i].h[FROM]);
		puts("</li>");
	}
	if (m[0].child)
		puts("</ul>");
	for (i = m[0].child; i; i = next(m, i, &depth)) {
		fputs("<article id=\"", stdout);
		anchor(m, i, 'm');
		fputs("\"><h2>", stdout);
		text(subject(&m[i]));
		fputs("</h2><p>", stdout);
		text(m[i].h[FROM]);
		fputs("<br>", stdout);
		text(m[i].h[DATE]);
		fputs("</p><p><a href=\"#", stdout);
		anchor(m, i, 't');
		fputs("\">Thread index</a>", stdout);
		if (m[i].parent) {
			fputs(" | <a href=\"#", stdout);
			anchor(m, m[i].parent, 'm');
			fputs("\">Parent message</a>", stdout);
		}
		puts("</p>");
		f = openmail(m[i].path, h);
		if (!body(f, h, -1, 0))
			puts("<p>No supported inline plain-text body.</p>");
		if (ferror(f) || fclose(f))
			die("read failed");
		freeheaders(h);
		puts("</article>");
	}
	puts("</main></html>");
}

int
main(int argc, char **argv)
{
	struct mail *m = NULL;
	struct text path = {0};
	size_t cap = 0, n = 1, i;
	long left = -1;
	FILE *f;

	if (argc != 1) {
		fprintf(stderr, "usage: find Maildir/cur Maildir/new -type f | LC_ALL=C sort | %s > index.html\n",
		    argv[0]);
		return EXIT_FAILURE;
	}
	m = grow(m, &cap, sizeof *m);
	m[0] = (struct mail){0};
	while (line(stdin, &path, &left)) {
		if (memchr(path.s, 0, path.n - 1))
			die("NUL in path list");
		if (!*path.s)
			continue;
		if (n == cap)
			m = grow(m, &cap, sizeof *m);
		m[n] = (struct mail){.path = path.s};
		path = (struct text){0};
		f = openmail(m[n].path, m[n].h);
		if (fclose(f))
			die("read failed");
		n++;
	}
	free(path.s);
	thread(m, n);
	render(m);
	for (i = 1; i < n; i++) {
		free(m[i].path);
		freeheaders(m[i].h);
	}
	free(m);
	if (fclose(stdout))
		die("write failed");
	return EXIT_SUCCESS;
}
