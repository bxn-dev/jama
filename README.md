# mailarchive

A suckless mailing list archive server. It is written in ISO C99 and runs as
CGI behind a web server, like cgit. It has a threaded index and a separate page
for each message. It needs no database, JavaScript, or IMAP server.

## Build

```sh
make
make test
```

## Serve a Maildir with Apache

Install the binary and create a manifest with one absolute message path per
line. Include only messages you intend to publish. Run these commands as a
user who can write to `/srv/archive` and read the Maildir:

```sh
install -d /srv/archive
install -m 755 mailarchive /srv/archive/mailarchive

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

Keep `/srv/archive` and the Maildir outside the web root. The Apache user must
be able to traverse the directories, execute the binary, and read the manifest
and messages.

Include [the Apache 2.4 example](examples/apache.conf) in your virtual host.
Enable the modules listed in the example.
Run `apachectl configtest` before reloading Apache. Open `/archive` on that
host to browse the public threads. Regenerate the manifest when messages are
added or moved.

For another CGI-capable web server, run the binary as a CGI program and set
`MAILARCHIVE_LIST` to the absolute path of the manifest.

## Export static HTML

The same manifest can produce one HTML page without CGI:

```sh
./mailarchive < /srv/archive/messages > index.html
```
