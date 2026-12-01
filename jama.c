#include <assert.h>
#include <limits.h>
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
	long start, end;
	size_t parent, child, next, seen;
};

struct key {
	char *id;
	size_t mail;
};

static int cgi_pending;

static void
response(const char *status)
{
	printf("Status: %s\r\nContent-Type: text/html; charset=utf-8\r\n\r\n", status);
	cgi_pending = 0;
}

static void
die(const char *s)
{
	if (cgi_pending)
		response("500 Internal Server Error");
	fprintf(stderr, "jama: %s\n", s);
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
openmail(const char *path)
{
	FILE *f = fopen(path, "rb");

	if (!f)
		die(path);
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
escape(FILE *out, int c)
{
	switch (c) {
	case '&': fputs("&amp;", out); break;
	case '<': fputs("&lt;", out); break;
	case '>': fputs("&gt;", out); break;
	default:
		if (c >= ' ' || c == '\n' || c == '\r' || c == '\t')
			putc(c, out);
	}
}

static void
text(const char *s)
{
	while (s && *s)
		escape(stdout, (unsigned char)*s++);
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
		die("cannot locate mail data");
	return pos;
}

static void
seek(FILE *f, long pos)
{
	if (fseek(f, pos, SEEK_SET))
		die("cannot seek to mail data");
}

static int
mboxsep(FILE *f, long *at)
{
	const char *s;
	int c;

	/* shortcut: mboxrd delimiters only; add a separate reader for Content-Length variants. */
	for (;;) {
		c = getc(f);
		s = "From ";
		if (c == 'F') {
			*at = position(f) - 1;
			for (; *s && c == *s; s++)
				c = getc(f);
		}
		while (c != '\n' && c != EOF)
			c = getc(f);
		if (c == EOF) {
			if (ferror(f))
				die("cannot read mbox");
			if (!*s)
				die("unterminated mbox separator");
			*at = position(f);
			return 0;
		}
		if (!*s)
			return 1;
	}
}

static struct mail *
addmail(struct mail *m, size_t *n, size_t *cap, FILE *f, char *path, long start, long end)
{
	if (*n == *cap)
		m = grow(m, cap, sizeof *m);
	m[*n] = (struct mail){.path = path, .start = start, .end = end};
	headers(f, m[*n].h, end < 0 ? -1 : end - start);
	++*n;
	return m;
}

static struct mail *
load(struct mail *m, size_t *n, size_t *cap, char *path)
{
	long start, end, resume;
	int mbox = !strncmp(path, "mbox:", 5), more;
	FILE *f;

	if (mbox)
		memmove(path, path + 5, strlen(path + 5) + 1);
	f = openmail(path);
	if (!mbox)
		m = addmail(m, n, cap, f, path, 0, -1);
	else {
		more = mboxsep(f, &end);
		if (end)
			die("mbox must begin with a From separator");
		if (!more)
			free(path);
		while (more) {
			start = position(f);
			more = mboxsep(f, &end);
			resume = position(f);
			if (start == end)
				die("empty message in mbox");
			seek(f, start);
			m = addmail(m, n, cap, f, path, start, end);
			if (more)
				seek(f, resume);
		}
	}
	if (fclose(f))
		die("read failed");
	return m;
}

static int
bodybyte(FILE *f, long *left, int *bol)
{
	int c = byte(f, left), probe;
	long pos, rest;
	const char *s;

	/* Strip one mboxrd quote before transfer decoding. */
	if (*bol > 0 && c == '>') {
		pos = position(f);
		rest = *left;
		do {
			probe = byte(f, &rest);
		} while (probe == '>');
		for (s = "From "; *s && probe == *s; s++)
			probe = byte(f, &rest);
		seek(f, pos);
		if (!*s)
			c = byte(f, left);
	}
	if (*bol >= 0)
		*bol = c == '\n';
	return c;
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
decoded(FILE *out, int c, int latin1)
{
	if (latin1 && c >= 128) {
		putc(192 | (c >> 6), out);
		putc(128 | (c & 63), out);
	} else
		escape(out, c);
}

static int
body(FILE *f, FILE *out, char **h, long end, int mbox, unsigned depth)
{
	static const char b64[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char mark[73] = "--", charset[32], *part[HEADERS];
	const char *enc = h[ENCODING], *type = h[TYPE], *p;
	long start, stop, resume, left;
	int c, a, b, latin1, found, bol = mbox ? 1 : -1;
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
			found = body(f, out, part, stop, mbox, depth + 1);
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
	fputs("<pre>\n", out);
	if (token(enc, "base64")) {
		while ((c = byte(f, &left)) != EOF && c != '=') {
			if (!c || !(p = strchr(b64, c)))
				continue;
			v = (v << 6) | (unsigned)(p - b64);
			bits += 6;
			if (bits >= 8) {
				bits -= 8;
				decoded(out, (int)((v >> bits) & 255), latin1);
			}
		}
	} else if (token(enc, "quoted-printable")) {
		c = bodybyte(f, &left, &bol);
		while (c != EOF) {
			if (c == '=') {
				a = bodybyte(f, &left, &bol);
				b = (a == '\r' || hex(a) >= 0) ? bodybyte(f, &left, &bol) : EOF;
				if (hex(a) >= 0 && hex(b) >= 0)
					decoded(out, 16 * hex(a) + hex(b), latin1);
				else if (a != '\n' && !(a == '\r' && b == '\n')) {
					escape(out, '=');
					if (a != EOF)
						decoded(out, a, latin1);
					c = b != EOF ? b : bodybyte(f, &left, &bol);
					continue;
				}
			} else
				decoded(out, c, latin1);
			c = bodybyte(f, &left, &bol);
		}
	} else
		while ((c = bodybyte(f, &left, &bol)) != EOF)
			decoded(out, c, latin1);
	fputs("</pre>\n", out);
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

static char *
anchor(const char *id, size_t i)
{
	static const char digits[] = "0123456789abcdef";
	const unsigned char *s;
	char number[sizeof i * CHAR_BIT + 1];
	struct text t = {0};

	/* shortcut: ID-less and duplicate messages use manifest positions. */
	if (!id) {
		snprintf(number, sizeof number, "%zu", i);
		for (s = (const unsigned char *)number; *s; s++)
			add(&t, *s);
	} else {
		add(&t, '-');
		for (s = (const unsigned char *)id; *s; s++) {
			add(&t, digits[*s >> 4]);
			add(&t, digits[*s & 15]);
		}
	}
	add(&t, '\0');
	return t.s;
}

static void
page(int cgi, const char *title)
{
	puts("<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
	    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
	    "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; "
	    "style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">");
	fputs("<title>", stdout);
	text(title);
	puts(" | Jama</title><style>"
	    "body{margin:0 auto;max-width:76rem;padding:1rem;font:1rem/1.45 "
	    "system-ui,sans-serif;color:#20242a;background:#fff;overflow-wrap:anywhere}"
	    "header{font-weight:bold;font-size:1.35rem;margin-bottom:.6rem}"
	    "nav{background:#e8edf5;border-bottom:2px solid #305580;padding:.45rem .7rem}"
	    "a{color:#174c89}h1{font-size:1.4rem}h2{font-size:1.2rem}"
	    "table{width:100%;border-collapse:collapse;table-layout:fixed}"
	    "th,td{text-align:left;vertical-align:top;padding:.35rem .5rem}"
	    "th{background:#e8edf5}th:first-child{width:50%}tr:nth-child(even){background:#f3f5f8}"
	    "td:first-child div{margin-inline-start:min(calc(var(--depth)*1ch),25%)}"
	    "article{border-top:1px solid #adb8c6;margin-top:1rem}"
	    "pre{max-width:90ch;padding:.8rem;background:#f3f5f8;white-space:pre-wrap}"
	    "@media(max-width:30rem){td,th{padding:.25rem;font-size:.875rem}}"
	    "</style><header>Jama - Just another mail archive</header>");
	printf("<nav><a href=\"%s#threads\">Threads</a></nav><main>\n", cgi ? "?" : "");
}

static void
indexpage(struct mail *m, int cgi)
{
	size_t i, depth = 0;

	puts("<h1 id=\"threads\">Threads</h1>");
	if (!m[0].child) {
		puts("<p>No messages.</p>");
		return;
	}
	puts("<table><thead><tr><th scope=\"col\">Subject</th>"
	    "<th scope=\"col\">From</th><th scope=\"col\">Date</th></tr></thead><tbody>");
	for (i = m[0].child; i; i = next(m, i, &depth)) {
		printf("<tr id=\"t%s\" style=\"--depth:%zu\"><td><div>", m[i].anchor, depth);
		if (depth)
			fputs("<span aria-hidden=\"true\">&#8627; </span>", stdout);
		printf("<a href=\"%sm%s\">", cgi ? "?id=" : "#", m[i].anchor);
		text(subject(&m[i]));
		fputs("</a></div></td><td>", stdout);
		text(m[i].h[FROM]);
		fputs("</td><td>", stdout);
		text(m[i].h[DATE]);
		puts("</td></tr>");
	}
	puts("</tbody></table>");
}

static void
payload(const struct mail *m, FILE *out)
{
	char *h[HEADERS];
	FILE *f = openmail(m->path);

	if (m->start)
		seek(f, m->start);
	headers(f, h, m->end < 0 ? -1 : m->end - m->start);
	if (!body(f, out, h, m->end, m->end >= 0, 0))
		fputs("<p>No supported inline plain-text body.</p>\n", out);
	if (ferror(f) || fclose(f))
		die("read failed");
	freeheaders(h);
}

static void
message(struct mail *m, size_t i, FILE *prepared)
{
	char buf[4096];
	size_t n;
	int cgi = prepared != NULL;
	const char *heading = cgi ? "h1" : "h2";

	printf("<article id=\"m%s\"><%s>", m[i].anchor, heading);
	text(subject(&m[i]));
	printf("</%s><p>", heading);
	text(m[i].h[FROM]);
	fputs("<br>", stdout);
	text(m[i].h[DATE]);
	printf("</p><p><a href=\"%s#t%s\">Thread index</a>", cgi ? "?" : "", m[i].anchor);
	if (m[i].parent)
		printf(" | <a href=\"%sm%s\">Parent message</a>", cgi ? "?id=" : "#",
		    m[m[i].parent].anchor);
	puts("</p>");
	if (prepared) {
		while ((n = fread(buf, 1, sizeof buf, prepared)))
			if (fwrite(buf, 1, n, stdout) != n)
				die("write failed");
		if (ferror(prepared))
			die("cannot read temporary response");
	} else
		payload(&m[i], stdout);
	puts("</article>");
}

int
main(int argc, char **argv)
{
	struct mail *m = NULL;
	struct text path = {0};
	size_t cap = 0, n = 1, i, selected = 0, depth = 0;
	long left = -1;
	FILE *list = stdin, *prepared = NULL;
	const char *method = getenv("REQUEST_METHOD"), *query = NULL, *manifest;
	int cgi = method != NULL, head = cgi && !strcmp(method, "HEAD");

	if (argc != 1) {
		fprintf(stderr, "usage: %s < manifest > index.html\n", argv[0]);
		fputs("Manifest: one mail file path or mbox:/path per line.\n"
		    "CGI: set MAILARCHIVE_LIST to the manifest path.\n", stderr);
		return EXIT_FAILURE;
	}
	if (cgi) {
		cgi_pending = 1;
		if (!head && strcmp(method, "GET")) {
			fputs("Allow: GET, HEAD\r\n", stdout);
			response("405 Method Not Allowed");
			return ferror(stdout) || fclose(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
		}
		query = getenv("QUERY_STRING");
		manifest = getenv("MAILARCHIVE_LIST");
		if (!manifest || !(list = fopen(manifest, "rb")))
			die("cannot open MAILARCHIVE_LIST");
	}
	m = grow(m, &cap, sizeof *m);
	m[0] = (struct mail){0};
	while (line(list, &path, &left)) {
		if (memchr(path.s, 0, path.n - 1))
			die("NUL in path list");
		if (!*path.s)
			continue;
		m = load(m, &n, &cap, path.s);
		path = (struct text){0};
	}
	if (cgi && fclose(list))
		die("cannot close MAILARCHIVE_LIST");
	free(path.s);
	thread(m, n);
	for (i = 1; i < n; i++) {
		m[i].anchor = anchor(m[i].anchor, i);
		if (query && !strncmp(query, "id=m", 4) && !strcmp(query + 4, m[i].anchor))
			selected = i;
	}
	if (selected) {
		/* Do not commit the CGI status until the MIME body has been read. */
		prepared = tmpfile();
		if (!prepared)
			die("cannot create temporary response");
		payload(&m[selected], prepared);
		if (ferror(prepared) || fflush(prepared) || fseek(prepared, 0, SEEK_SET))
			die("cannot write temporary response");
	}
	if (cgi)
		response(query && *query && !selected ? "404 Not Found" : "200 OK");
	if (!head) {
		page(cgi, selected ? subject(&m[selected]) : "Threads");
		if (selected)
			message(m, selected, prepared);
		else if (query && *query)
			puts("<h1>Message not found</h1>");
		else {
			indexpage(m, cgi);
			if (!cgi)
				for (i = m[0].child; i; i = next(m, i, &depth))
					message(m, i, NULL);
		}
		puts("</main></html>");
	}
	if (prepared && fclose(prepared))
		die("cannot close temporary response");
	for (i = n - 1; i > 0; i--) {
		/* Messages from one mailbox share the path. */
		if (m[i].path != m[i - 1].path)
			free(m[i].path);
		free(m[i].anchor);
		freeheaders(m[i].h);
	}
	free(m);
	if (fclose(stdout))
		die("write failed");
	return EXIT_SUCCESS;
}
