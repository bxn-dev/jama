#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

printf '%s\r\n' 'sUbJeCt: <Root> & news' 'Message-ID: <a>' \
	'From: Alice <alice@example.org>' 'Date: Tue, 1 Dec 2026 10:00:00 +0000' \
	'' '<b>Plain & safe</b>' 'From: not a separator' '>From standalone' > "$tmp/root message"
cat > "$tmp/reply" <<'EOF'
Subject: Reply
Message-ID: <b>
References: <a>
 <missing>
Content-Type: text/plain; charset=UTF-8
Content-Transfer-Encoding: quoted-printable

=3Creply=3E=
 & caf=C3=A9
EOF
cat > "$tmp/leaf" <<'EOF'
Subject: Leaf
Message-ID: <c>
In-Reply-To: <b>
Content-Transfer-Encoding: base64

PGxlYWY+Jg==
EOF
cat > "$tmp/html" <<'EOF'
Subject: HTML
Message-ID: <d>
Content-Type: text/html

OMIT-HTML
EOF
cat > "$tmp/attachment" <<'EOF'
Subject: Attachment
Content-Type: text/plain
Content-Disposition: attachment; filename=x

OMIT-ATTACHMENT
EOF
printf 'Subject: Cycle E\nMessage-ID: <e>\nReferences: <f>\n\nE\n' > "$tmp/e"
printf 'Subject: Cycle F\nMessage-ID: <f>\nReferences: <e>\n\nF\n' > "$tmp/f"
printf 'Subject: Duplicate\nMessage-ID: <a>\n\nDuplicate\n' > "$tmp/duplicate"
cat > "$tmp/multipart" <<'EOF'
Subject:
 Nested multipart
Message-ID: <g>
Content-Type: multipart/mixed; boundary="outer"

OMIT-PREAMBLE
--outer
Content-Type: text/plain
Content-Disposition: attachment

OMIT-PART-ATTACHMENT
--outer
Content-Type: multipart/alternative; boundary=inner

--inner
Content-Type: text/html

OMIT-PART-HTML
--inner
Content-Type: text/plain;
 charset="ISO-8859-1"
Content-Transfer-Encoding: quoted-printable

Ol=E1 & friends
--inner--
--outer--
OMIT-EPILOGUE
EOF

printf '%s\n' "$tmp/leaf" "$tmp/reply" "$tmp/root message" "$tmp/html" \
	"$tmp/attachment" "$tmp/e" "$tmp/f" "$tmp/duplicate" "$tmp/multipart" |
	./jama > "$tmp/index.html"
sed -n 's/^<tr id="\([^"]*\)" style="--depth:\([0-9]*\)">.*/\1 \2/p' \
	"$tmp/index.html" > "$tmp/threads"
cat > "$tmp/expected" <<'EOF'
t-61 0
t-62 1
t-63 2
t-64 0
t5 0
t-66 0
t-65 1
t8 0
t-67 0
EOF
diff -u "$tmp/expected" "$tmp/threads"
for text in '<header>Jama - Just another mail archive</header>' \
	'&lt;Root&gt; &amp; news' 'Alice &lt;alice@example.org&gt;' \
	'Tue, 1 Dec 2026 10:00:00 +0000' '&lt;b&gt;Plain &amp; safe&lt;/b&gt;' \
	'From: not a separator' '&gt;From standalone' '&lt;reply&gt; &amp; café' '&lt;leaf&gt;&amp;' \
	'>Nested multipart</a>' 'Olá &amp; friends' \
	'href="#m-62">Parent message' 'href="#t-61">Thread index'
do
	grep -Fq "$text" "$tmp/index.html"
done
if grep -Eq 'OMIT-|<b>Plain|^--(inner|outer)' "$tmp/index.html"; then
	exit 1
fi

printf '%s\n' "$tmp/root message" "$tmp/reply" | ./jama > "$tmp/update"
grep -Fq '<article id="m-61">' "$tmp/update"
./jama </dev/null | grep -Fq 'No messages.'
if printf '%s\n' "$tmp/missing" | ./jama > "$tmp/bad" 2>/dev/null; then
	exit 1
fi
test ! -s "$tmp/bad"

export MAILARCHIVE_LIST="$tmp/manifest"
printf '%s\n' "$tmp/root message" "$tmp/reply" "$tmp/leaf" > "$MAILARCHIVE_LIST"

REQUEST_METHOD=GET QUERY_STRING= ./jama > "$tmp/cgi-index"
grep -q '^Status: 200 OK' "$tmp/cgi-index"
grep -q '^Content-Type: text/html; charset=utf-8' "$tmp/cgi-index"
grep -Fq 'href="?id=m-62">Reply' "$tmp/cgi-index"
grep -Fq '</td><td>Tue, 1 Dec 2026 10:00:00 +0000</td>' "$tmp/cgi-index"
if grep -Eq '<article|Plain &amp; safe|reply&gt; &amp;' "$tmp/cgi-index"; then
	exit 1
fi

REQUEST_METHOD=GET QUERY_STRING=id=m-62 ./jama > "$tmp/cgi-message"
grep -q '^Status: 200 OK' "$tmp/cgi-message"
grep -Fq '<article id="m-62"><h1>Reply' "$tmp/cgi-message"
grep -Fq 'href="?#t-62">Thread index' "$tmp/cgi-message"
grep -Fq 'href="?id=m-61">Parent message' "$tmp/cgi-message"
grep -Fq '&lt;reply&gt; &amp; café' "$tmp/cgi-message"
if grep -Eq '<table|Plain &amp; safe|&lt;leaf&gt;' "$tmp/cgi-message"; then
	exit 1
fi

REQUEST_METHOD=GET QUERY_STRING='id=m-not-found' ./jama > "$tmp/cgi-missing"
grep -q '^Status: 404 Not Found' "$tmp/cgi-missing"
grep -Fq '<h1>Message not found</h1>' "$tmp/cgi-missing"

REQUEST_METHOD=HEAD QUERY_STRING=id=m-62 ./jama > "$tmp/cgi-head"
printf 'Status: 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n\r\n' > "$tmp/cgi-headers"
cmp "$tmp/cgi-headers" "$tmp/cgi-head"

REQUEST_METHOD=POST QUERY_STRING= ./jama > "$tmp/cgi-post"
grep -q '^Status: 405 Method Not Allowed' "$tmp/cgi-post"
grep -q '^Allow: GET, HEAD' "$tmp/cgi-post"

if REQUEST_METHOD=GET QUERY_STRING= MAILARCHIVE_LIST="$tmp/missing" \
	./jama > "$tmp/cgi-error" 2>/dev/null; then
	exit 1
fi
grep -q '^Status: 500 Internal Server Error' "$tmp/cgi-error"

printf 'Subject: Broken MIME\nMessage-ID: <z>\nContent-Type: multipart/mixed; boundary=z\n\n--z\nContent-Type: text/\000plain\n\nbody\n--z--\n' \
	> "$tmp/broken"
printf '%s\n' "$tmp/broken" >> "$MAILARCHIVE_LIST"
for method in GET HEAD; do
	if REQUEST_METHOD="$method" QUERY_STRING=id=m-7a ./jama \
		> "$tmp/cgi-broken" 2>/dev/null; then
		exit 1
	fi
	printf 'Status: 500 Internal Server Error\r\nContent-Type: text/html; charset=utf-8\r\n\r\n' \
		> "$tmp/cgi-headers"
	cmp "$tmp/cgi-headers" "$tmp/cgi-broken"
done

cat > "$tmp/list mailbox" <<'EOF'
From list@example.org Tue Dec  1 10:00:00 2026
Subject: Mailbox reply
Message-ID: <mbox-reply>
References: <a>
Content-Type: multipart/mixed; boundary=plain

--plain
Content-Type: text/plain
Content-Transfer-Encoding: quoted-printable

>From quoted=20line
>>From already quoted
>From: not a separator
=3EFrom encoded
--plain--

From list@example.org Tue Dec  1 10:10:00 2026
Subject: Second mailbox message
Message-ID: <mbox-second>

>From second message

From list@example.org Tue Dec  1 10:20:00 2026
Subject: Third mailbox message
Message-ID: <mbox-third>

EOF
printf 'Last line without a newline' >> "$tmp/list mailbox"
: > "$tmp/empty"
printf '%s\n' "mbox:$tmp/empty" "mbox:$tmp/list mailbox" "$tmp/root message" \
	> "$MAILARCHIVE_LIST"
./jama < "$MAILARCHIVE_LIST" > "$tmp/mbox-static"
REQUEST_METHOD=GET QUERY_STRING= ./jama > "$tmp/mbox-index"
REQUEST_METHOD=GET QUERY_STRING=id=m-6d626f782d7265706c79 ./jama > "$tmp/mbox-message"
REQUEST_METHOD=GET QUERY_STRING=id=m-6d626f782d7365636f6e64 ./jama > "$tmp/mbox-second"
for html in "$tmp/mbox-static" "$tmp/mbox-message"; do
	grep -Fxq 'From quoted line' "$html"
	grep -Fxq '&gt;From already quoted' "$html"
	grep -Fxq '&gt;From: not a separator' "$html"
	grep -Fxq '&gt;From encoded' "$html"
done
grep -Fxq 'From second message' "$tmp/mbox-second"
grep -Fq 'Last line without a newline' "$tmp/mbox-static"
grep -Fq 'id="t-6d626f782d7265706c79" style="--depth:1"' "$tmp/mbox-index"
grep -q '^Status: 200 OK' "$tmp/mbox-message"
grep -Fq 'href="?id=m-61">Parent message' "$tmp/mbox-message"
if grep -Eq 'Last line|^From list@example\.org' "$tmp/mbox-second"; then
	exit 1
fi

printf '%s\n' "mbox:$tmp/root message" > "$MAILARCHIVE_LIST"
if REQUEST_METHOD=GET QUERY_STRING= ./jama > "$tmp/mbox-bad" 2>/dev/null; then
	exit 1
fi
grep -q '^Status: 500 Internal Server Error' "$tmp/mbox-bad"
