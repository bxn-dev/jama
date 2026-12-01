mailarchive - mailing list archive
==================================

mailarchive turns mail files into a threaded HTML archive. It runs as a CGI
program with one page per message or writes the whole archive to a single HTML
file. It needs no database, JavaScript, or IMAP server.

Requirements
------------

To build mailarchive, you need an ISO C99 compiler and `make`. To serve it as
CGI, you need a web server with CGI support.

Installation
------------

Run `make` to build `mailarchive` and `make test` to check both output modes.
For the Apache example below, install the binary outside the web root:

```sh
install -d /srv/archive
install -m 755 mailarchive /srv/archive/mailarchive
```

Preparing the archive
---------------------

Make a list with one absolute path to a mail file per line. Each file must
contain one message. The example uses `cur` and `new` from a public Maildir.
Run it as a user who can read the Maildir and write to `/srv/archive`.

> [!IMPORTANT]
> List only messages you intend to publish. Keep the Maildir and the path list
> outside the web root.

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

Running mailarchive
-------------------

Include [the Apache 2.4 example](examples/apache.conf) in your virtual host.
Enable the modules named in the example. The web server user must be able to
traverse the directories, execute the binary, and read the list and messages.
Run `apachectl configtest` before reloading Apache. Then open `/archive`.

With another web server, run `mailarchive` as CGI and set `MAILARCHIVE_LIST`
to the absolute path of the list.

For static HTML, pass the same list on standard input and open `index.html`:

```sh
./mailarchive < /srv/archive/messages > index.html
```

Both modes show only supported inline plain-text bodies. HTML parts and
attachments are not shown.
