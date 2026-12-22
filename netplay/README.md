# Network Play connection

WebSocket client, room protocol and a small relay, taken from the Excite Truck
project's `netplay` library (same author). Both projects talk to the same
Cloudflare relay (`netplay/server/cloudflare` in that repository). It only
passes messages between the players of one room, so it needed no change; keep
`protocol.h` in step with it. What the two copies of this game say to each
other is in `src/app/online.cpp`.
