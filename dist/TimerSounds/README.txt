Timer.mcdock - voices
=====================

The countdown is spoken at 10 minutes, 2:30, 2 minutes, 1 minute and
30 seconds, then from 10 down to 1, and at the end. Without a voice the
plugin rings a bell at the end.

The voices that come with the plugin are one file each, in Plugins:

  Timer_pl_erinome.voice   Erinome (Polish)
  Timer_pl_charon.voice    Charon (Polish)
  Timer_en_erinome.voice   Erinome (English)

They are synthetic: Google Gemini made them (gemini-3.8-flash-tts). They are
not recordings of people. Choose one in the menu of the icon, "Voice: ...".

Your own voice
--------------
Make a drawer Plugins/TimerSounds/<name>/ (a short name, no spaces) with
IFF 8SVX files: 8 bit, mono, not compressed, 4000 to 44100 Hz, at most
131070 bytes each. It shows up when the voice window is opened again.

  Moment          Polish names                English names
  "Attention"     01_uwaga.8svx               01_attention.8svx
  10 minutes      02_10_minut.8svx            02_10_minutes.8svx
  2 minutes       03_2_minuty.8svx            03_2_minutes.8svx
  and 30 seconds  04_i_30_sekund.8svx         04_and_30_seconds.8svx
  1 minute        05_1_minuta.8svx            05_1_minute.8svx
  30 seconds      06_30_sekund.8svx           06_30_seconds.8svx
  10 ... 1        07_10, 08_09, 09_08, 10_07, 11_06, 12_05, 13_04,
                  14_03, 15_02, 16_01 (.8svx, the same in both)
  The end         17_koniec_odliczania.8svx   17_countdown_complete.8svx

The Polish names are used when 01_uwaga.8svx is there, the English ones
otherwise. A file that is missing is skipped.


Po polsku
---------
Glosy dolaczone do wtyczki to pliki Plugins/Timer_<nazwa>.voice. Sa
syntetyczne (Google Gemini), to nie sa nagrania lektorow. Glos wybiera sie
w menu ikonki: "Glos: ...".

Wlasny glos: szuflada Plugins/TimerSounds/<nazwa>/ z plikami IFF 8SVX
o nazwach z tabeli wyzej (8 bitow, mono, bez kompresji, do 131070 bajtow).
