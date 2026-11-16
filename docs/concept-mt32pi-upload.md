# Concept: GOGExtract uploads the SoundFont to the mt32-pi

Status: concept 2026-11-16, written onto branch `midi-m4` and built there
(the user: "add an optional upload to the mt-32 via throttled ftp with
progress bar to the gogextractor. This should include autodiscovery of the
pi and manuel ip input as fallback"; the day's standing word: continue the
MIDI milestones without asking back). The questions below carry the
recommendation taken; the user reviews the branch.

## Tried on the real mt32-pi (2026-11-16, the user at it)

GOGExtract (this branch) on the PiStorm (Roadshow), `MT32PI AUTO`:

1. `DLS Work:Doom64/DOOMSND.DLS TO RAM:GXTest MT32PI AUTO`: the SoundFont
   made, the mt32-pi found by its name (`mt32-pi` -> 192.168.2.43 through
   the PiStorm's resolver), login, LIST: the same size there -- nothing
   sent. The mt32-pi answered on afterwards.
2. The card's copy deleted from the Mac (one FTP DELE, the user's word).
3. `UPLOAD RAM:GXTest/zz_DOOMSND.SF2 MT32PI AUTO`: found again, 3.0 MB sent
   in under two minutes (the full paced 32 KB/s -- the Mac's upload the
   same morning had needed 11 minutes), the size afterwards right, RC 0;
   the mt32-pi answered on afterwards (no off-and-on needed for the
   network this time; for its SoundFont list it is).
4. After the user switched it off and on: MUSINTRO from the Mac
   (`tools/midi_udp.py --font 1`) on the uploaded file -- "it sounded
   right" (the user).

## What mt32-pi's FTP server does (MEASURED 2026-11-16, the user's mt32-pi)

- mt32-pi v0.12.1, `mt32-pi.cfg` `[network] ftp = on`, default login
  `mt32-pi` / `mt32-pi`; banner `220 Welcome to the mt32-pi v0.12.1
  embedded FTP server!`. The folder is `/SD/soundfonts`.
- No FEAT, APPE or REST (`502 Command not implemented`): no resuming.
- An unpaced 3.2 MB STOR stalled after 1.83 MB (the Mac's send queue full,
  ping alive). Paced to at most 32 KB/s in 4 KB pieces it completed in 11
  minutes; the device took as little as ~2.5 KB/s at times (its SD writes).
- A first session with `LIST <path>` commands ended in a Guru Meditation;
  plain `LIST` after `CWD` was fine. After the long upload the device left
  the network and needed switching off and on.
- It reads its soundfonts folder only at startup.

## What GOGExtract does

    GOGExtract ... SF2 MT32PI AUTO|<address>   after making zz_DOOMSND.SF2
    GOGExtract DLS <file> MT32PI AUTO|<address>
    GOGExtract UPLOAD <zz_DOOMSND.SF2> [MT32PI AUTO|<address>]

1. **Finding the mt32-pi** (AUTO, the window's Find): the name `mt32-pi`
   (its configuration's default host name, which home routers put into
   their DNS) through the resolver; else the Amiga's own network (/24 of
   its own address): port 21 of each address, 32 at a time, a 1.5 s
   connect and a 1 s wait for the greeting -- an mt32-pi's names itself.
   Each probe says QUIT before it closes. About 12 s for the whole network.
   An address typed by hand (name or IP, `:port` optional) is the fallback
   and always wins.
2. **The upload**: USER, PASS, TYPE I, CWD /SD/soundfonts, LIST (is the
   file there with the same size? then nothing to send), PASV + STOR
   zz_DOOMSND.SF2 paced to 32 KB/s in 4 KB pieces -- a piece the device does
   not take within 30 s ends the upload --, PASV + LIST again (the size
   must match), QUIT. No other commands (no FEAT, no LIST with a path).
3. **Afterwards**: the message says to switch the mt32-pi off and on (it
   reads its SoundFonts at startup; after a long upload it may also have
   left the network), then Options > Sound > Music: mt32-pi.

Without bsdsocket.library (no TCP/IP stack running) the upload is ghosted
and the Shell says why.

## The window

```
 ,- DOOM 64's files from GOG's installer ----------------------.
 |  GOG installer [setup_doom_64_20220523_(56385).exe   ] [f]  |
 |  Into drawer   [Work:Doom64                          ] [d]  |
 `-------------------------------------------------------------'
 ,- The music on an mt32-pi -----------------------------------.
 |  [x] Make zz_DOOMSND.SF2 (its SoundFont)                     |
 |  [x] Upload it to the mt32-pi at [192.168.2.43     ] [Find]  |
 `-------------------------------------------------------------'
 [==================== 42% =====================]
 Uploading zz_DOOMSND.SF2: 1.3 of 3.1 MB, 7 min left
 [Extract]                                        [Cancel]
```

The progress runs through the same gauge and line; Stop (Cancel while it
works) ends the upload -- the partial file stays on the card and the
message says so. Find runs the search with the gauge and fills the field.

## The Installer

After "Do you play Doom 64's music on an mt32-pi?" (Yes): "Upload
zz_DOOMSND.SF2 to the mt32-pi over the network now?" (default No: it takes
about ten minutes and needs `ftp = on` in the mt32-pi's configuration) --
Yes passes `MT32PI AUTO`.

## Questions, with the recommendation taken

1. Discovery order: the name, then the network scan, the typed address
   always first when there is one. *Taken.*
2. Pace: 32 KB/s in 4 KB pieces, 30 s for a piece. *Taken (measured).*
3. The same file already there (same size): nothing sent. *Taken.*
4. Login: mt32-pi/mt32-pi; other ones by `USER`/`PASS` arguments only (no
   fields in the window). *Taken.*
5. No reboot over UDP MIDI afterwards (a device that left the network does
   not hear it); the message asks for off and on. *Taken.*

## Tests

- `tools/fake_mt32pi_ftp.py`: a host server that answers as mt32-pi's does
  (the greeting, the commands above, 502 for the rest, a slow STOR) and
  keeps what it receives.
- `gmake gogextract-ftpcheck`: the host build uploads to it and finds it
  (a scan list instead of the real network), byte for byte.
- FS-UAE: GOGExtract UPLOAD ... MT32PI 127.0.0.1:2121 against the same
  server (127.0.0.1 in FS-UAE is the Mac).
- The real mt32-pi: with the user at it (it may need off and on).
