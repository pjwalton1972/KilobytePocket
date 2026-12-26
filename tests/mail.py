# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Email on the web server, as far as that goes without a mail server: what messages come to in the Psion's marks, and what's
made of what it sends."""
import email, os, random, sys
from email.message import EmailMessage
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'server'))
sys.dont_write_bytecode = True
import mail, pocketweb


def is_(what, got, want):
    if got != want:
        print(f'{what}: {got!r}, not {want!r}')
        sys.exit(1)


def html(s):
    r = mail.Reader()
    r.feed(s)
    r.close()
    return r.body(), r.links


is_('words', html('<p>Some <b>bold</b> words</p><p>More')[0], '\x01pSome \x04bold \x05words\n\x01pMore')
is_('a link', html('<a href="https://a.example/?b=1&amp;c=2">here</a>.'), ('\x01p\x02000here\x03.', ['https://a.example/?b=1&c=2']))
is_('one that does something', html('<a href="javascript:x()">here</a>'), ('\x01phere', []))
is_('what is hidden', html('<style>a{}</style><div style="display: none">secret</div><script>x</script>seen<!-- no -->')[0], '\x01pseen')
is_('lists', html('<ul><li>One<li>Two<ul><li>Deep</ul></ul>')[0], '\x01AOne\n\x01ATwo\n\x01BDeep')
is_('a table', html('<table><tr><td>A</td><td>1</td></tr><tr><td>B</td><td>2</td></tr></table>')[0], '\x01pA\xa0\xa01\n\x01nB\xa0\xa02')
is_('quoted', html('<blockquote>Once</blockquote>after')[0], '\x01qOnce\n\x01pafter')
l = []
is_('lines put together', mail.from_plain('This is a line that goes on for about seventy letters so that it is\nbroken here.\n\nShort\nlines\n> said\n\nwww.a.example/x.', l), '\x01pThis is a line that goes on for about seventy letters so that it is broken here.\n\x01pShort\n\x01nlines\n\x01qsaid\n\x01p\x02000www.a.example/x\x03.')
is_('its link', l, ['http://www.a.example/x'])
for s in ('INBOX', 'Caf\u00e9', 'A&B', '\u65e5\u672c\u8a9e', 'Sent Items'):
    is_('a folder', mail.from_utf7(mail.to_utf7(s)), s)
is_('and as it is sent', mail.to_utf7('Caf\u00e9 & co'), 'Caf&AOk- &- co')
is_('ranges', mail.ranges([5, 1, 2, 3, 9, 8]), '1:3,5,8:9')
is_('and back', mail.unranges('1:3,5,x,8:9'), {1, 2, 3, 5, 8, 9})
is_('where Yahoo is', mail.servers('a@yahoo.co.uk'), (['imap.mail.yahoo.com'], ['smtp.mail.yahoo.com']))
is_('and somewhere at home', mail.servers('a@b.example')[0], ['imap.b.example', 'mail.b.example', 'b.example'])

a = {'name': 'Pete Walton', 'address': 'pete@a.example'}
m, every, f = mail.compose(a, 'Id\t1\nTo\t"Smith, Bob" <bob@x.example>, ann@x.example,\nBcc\tsecret@x.example\nSubject\tCaf\u00e9\nReply\t<1@x>\nAnswers\t5 6 INBOX\nFile\tf0\tA b.txt\n\nHello \u00a3\n', lambda n: b'data')
is_('who it goes to', every, ['bob@x.example', 'ann@x.example', 'secret@x.example'])
n = email.message_from_bytes(m.as_bytes())
is_('who it says', mail.decoded(n['To']), '"Smith, Bob" <bob@x.example>, ann@x.example')
is_('the secret one', 'secret' in m.as_string(), False)
is_('its subject, and what it answers', (mail.decoded(n['Subject']), n['In-Reply-To'], f['Answers']), ('Caf\u00e9', '<1@x>', '5 6 INBOX'))
_, body, _, files = mail.boiled(m.as_bytes())
is_('its words, and what is with it', (body, [(x[0], x[3]) for x in files]), ('\x01pHello \u00a3', [('A b.txt', b'data')]))
for bad in ('To\tnobody\n\nx', 'To\t\n\nx', 'To\ta@b\nc@d.example\n\nx'.replace('\nc', ', <c d')):
    try:
        mail.compose(a, bad, None)
        is_('a bad address', bad, '')
    except mail.Trouble:
        pass
# A header can't be added by way of a subject.
m, _, _ = mail.compose(a, 'To\ta@b.example\nSubject\tx\rBcc: y@z.example\n\nx', None)
is_('a subject with more in it', m['Bcc'], None)

# Rubbish does no harm.
e = EmailMessage()
e['From'], e['Subject'] = 'A <a@b.example>', 'x'
e.set_content('Plain words')
e.add_alternative('<h1>Big</h1><table><tr><td><a href="http://a.example"><b>x</b></a></table><pre>a\n b</pre>', subtype='html')
e.add_attachment(b'x' * 500, maintype='image', subtype='png', filename='a.png')
good = e.as_bytes()
random.seed(3)
for i in range(1500):
    b = bytearray(good)
    for _ in range(random.randrange(12)):
        k = random.randrange(len(b))
        b[k:k + random.randrange(9)] = bytes(random.randrange(256) for _ in range(random.randrange(5)))
    msg, got, n = mail.page(bytes(b), True, 1 << 20)
    pocketweb.pack(got, 1, 1)
print('the mail is as it should be')
