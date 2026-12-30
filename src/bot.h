/*
 bot.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2026 Andy Alt

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.

*/

#ifndef __BOT_H
#define __BOT_H

#include <stdint.h>

#include "types.h"

/* Bots wait a random time, about as long as a person would. */
#define BOT_DELAY_NORMAL (-1)

/* Join a server and play until the connection closes. This is what a bot process
 * does; src/server/bots.c starts them. delay_ms is the wait before each
 * action and before picking a game, or BOT_DELAY_NORMAL. Clears the token.
 * Returns an exit code. */
int bot_run(const char *host, uint16_t port, const char *nick,
            unsigned char token[RECONNECT_TOKEN_LEN], int32_t delay_ms);

#endif
