# mailarchive

A suckless mailing list archive server. It is written in ISO C99 and runs as
CGI behind a web server, like cgit. It has a threaded index and a separate page
for each message. It needs no database, JavaScript, or IMAP server.

## Build

```sh
make
make test
```

## Serve a Maildir

Install the `mailarchive` binary at `/srv/archive/mailarchive`. Put the absolute
paths of the messages you want to publish in a manifest, one per line:

```sh
find /srv/mail/Maildir/cur /srv/mail/Maildir/new -type f |
    LC_ALL=C sort > /srv/archive/messages
```

Keep the manifest and mail files outside the web root. Give the web server
read access to both. Install this executable script at a CGI endpoint:

```sh
#!/bin/sh
export MAILARCHIVE_LIST=/srv/archive/messages
exec /srv/archive/mailarchive
```

Open the CGI endpoint to browse the threads. Rebuild the manifest when
messages are added or moved. To generate a single static page instead, run
`./mailarchive < /srv/archive/messages > index.html`.
