Jama - Just another mail archive
================================

Jama turns mail files and mbox files into a threaded HTML archive. It runs as a CGI
program with one page per message or writes the whole archive to a single HTML
file. No database, no JavaScript, no IMAP server. Just C.

Requirements
------------

To build Jama, you need an ISO C99 compiler and `make`. To serve it as
CGI, you need a web server with CGI support.

Installation
------------

Run `make` to build `jama` and `make test` to check both output modes.
For the Apache example below, install the binary outside the web root:

```sh
install -d /srv/archive
install -m 755 jama /srv/archive/jama
```

Preparing the archive
---------------------

Use one entry per line: an absolute path to a single-message file, or
`mbox:/absolute/path` to publish every message in an mboxrd file. You can mix
the two forms. mbox variants that use `Content-Length` are not supported.

Use an unchanged snapshot instead of a live mbox: Jama reads message offsets
and may reopen the file later. To create a list for one snapshot:

```sh
printf '%s\n' 'mbox:/srv/mail/public-snapshot.mbox' > /srv/archive/messages
```

For a Maildir, the example below uses `cur` and `new` from a public Maildir.
Run it as a user who can read the Maildir and write to `/srv/archive`.

```sh
(
    set -e
    list=$(mktemp /srv/archive/messages.XXXXXX)
    trap 'rm -f "$list"' 0
    find /srv/mail/Maildir/cur /srv/mail/Maildir/new -type f > "$list"
    LC_ALL=C sort -o "$list" "$list"
    chmod 644 "$list"
    mv -f "$list" /srv/archive/messages
)
```

Regenerate the list when messages are added, moved, or removed.

Running Jama
------------

Include [the Apache 2.4 example](examples/apache.conf) in your web host.
Enable the modules named in the example. The web server user must be able to
traverse the directories, execute the binary, and read the list and messages.
Run `apachectl configtest` before reloading Apache. Then open `/archive`.

With another web server, run `jama` as CGI and set `MAILARCHIVE_LIST`
to the absolute path of the list.

For multiple public mailing lists, use
[a separate URL and manifest per list](examples/apache-multiple-lists.conf).
Deliver each list to its own Maildir and update its manifest after delivery.
Jama reads the manifest on every CGI request; it does not receive mail itself.

For static HTML, pass the same list on standard input and open `index.html`:

```sh
./jama < /srv/archive/messages > index.html
```

Both modes show only supported inline plain-text bodies. HTML parts and
attachments are not shown.
