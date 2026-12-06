// Minimal HTTP/SSE transport for the DIV console (port 80).
// Implemented in div_http.cpp: GET /api/hello|state|tools|events, SSE /api/sse,
// POST /api/cmd, and the embedded page at "/". No TLS, no login (contract §6.4).
#pragma once

namespace divhttp {
void begin();
void tick();
void shellPump();
void stop();
// Called after an event/state change so SSE clients flush promptly.
void wake();
int sseClients();
}  // namespace divhttp
