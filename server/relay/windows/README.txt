spindle relay for Windows
=========================

The server online play goes through. Run it on a PC that stays on while people play.
The full guide is docs/ONLINE.md, "Hosting on a Windows PC" (in the game's zip and on GitHub).

1. Start it with one of these:
   start-relay-playit.bat    with a free playit.gg UDP tunnel to 127.0.0.1 port 47100: no router
                             changes, works behind CGNAT, players never see your home address
   start-relay-network.bat   for friends on the same Wi-Fi, or with UDP port 47100 forwarded on
                             your router to this PC
2. Leave its window open. Ctrl+C or closing the window stops it, and tells every room first.
3. Stop the PC from sleeping while you host (Settings, System, Power).
4. Tell the game where it is: the GitHub repository variable SPINDLE_RELAY_ADDRESS for new builds,
   or [Online] server = host:port in a player's settings.ini.

The first time, Windows may say "Windows protected your PC" because the program is not signed:
choose More info, then Run anyway.

What it does: listens on one UDP port, makes no outbound connections, keeps rooms in memory only,
writes no files, and logs counts only (never addresses, room codes, names or payloads).

  spindle_relay.exe [--port 47100] [--bind ADDRESS] [--max-rooms 4096] [--stats-seconds 60]
