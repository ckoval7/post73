# Working on Post73

## Writing

This covers everything people read: the app's labels, messages and tooltips, the
installer, the README and docs, release notes, and pull requests. Code comments don't
matter as much.

Write the way you'd explain it to another ham at a club meeting. Read each line out loud,
and if nobody would say it, rewrite it.

- Use whole sentences and talk to the reader as "you". Labels, buttons and status text
  can be short.
- Say who does what: "Post73 will keep trying", "Couldn't save the draft".
- Use contractions: don't, can't, isn't, you'll.
- Don't write "needs no X", "there is no X to install" or "X is not needed". Say "You
  don't need X".
- Use the words hams and computer users already use: admin rights, gateway, off the air,
  signed in. Don't make up new names for things.
- For an error, say what went wrong and then what to try.
- Don't cram two thoughts together with a colon. Use "because", "so" or a second sentence.
- Keep the facts exact. Don't drop a warning or claim something works to make a line read
  better. If something has only been tried with simulated radios, say so.
- Pat comes with Post73, and people don't have to set it up. Say it that way, and don't
  call it hidden.
- If a line already reads fine, leave it alone.

| Instead of | Write |
|---|---|
| It needs no administrator. | You don't need admin rights to install it. |
| The draft could not be saved. | Couldn't save the draft. |
| Passed over because the channel stayed busy: 3. | Skipped because the channel stayed busy: 3. |
| %1 can be called once the radio is connected. | You can call %1 once the radio is connected. |
| This message is a form that has a form for the reply. | This form has its own reply form. |
| Set PTT to None: this app keys the radio. | Set PTT to None, because Post73 keys the radio. |
| Greatest distance | Maximum distance |

Messages from the modem that the app looks for, in `desktop/station.cpp`, have to match
what `ardopb` prints. Change both or neither.
