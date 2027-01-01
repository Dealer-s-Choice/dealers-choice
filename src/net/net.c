/*
 net.c
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025,2026 Andy Alt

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

#include "net.h"
#include "game.h"
#include "util.h"
#include <limits.h>
#include <sodium.h>

static void fill_player_message(struct player_message_builder_t *builder, const Player_t *src) {
  player__init(&builder->msg);
  hand__init(&builder->hand);

  // Name
  builder->msg.nick = (char *)src->nick;

  // ID and Chips
  builder->msg.id = src->id;
  builder->msg.coins = src->coins;
  builder->msg.in = src->in;
  builder->msg.winner = src->winner;
  builder->msg.is_connected = src->is_connected;
  builder->msg.is_admin = src->is_admin;

  // Hand
  for (int i = 0; i < MAX_HAND_SIZE; ++i) {
    card__init(&builder->cards[i]);
    builder->cards[i].face_val = src->hand.card[i].face_val;
    builder->cards[i].suit = src->hand.card[i].suit;
    builder->card_ptrs[i] = &builder->cards[i];
  }

  builder->hand.n_card = MAX_HAND_SIZE;
  builder->hand.card = builder->card_ptrs;
  builder->msg.hand = &builder->hand;
}

/* The bot indexes arrays by rank and suit, so a card outside the deck (only a
 * faulty or hostile server sends one) becomes a null card. Rank 0 is a slot that
 * has not been dealt yet. */
static DH_Card card_from_message(const Card *msg) {
  DH_Card card = {.face_val = msg->face_val, .suit = msg->suit};
  if (DH_is_card_null(card) || DH_is_card_back(card))
    return card;
  if (card.face_val < 0 || card.face_val > DH_CARD_KING || card.suit < 0 ||
      card.suit >= DH_SUIT_MAX)
    return DH_card_null;
  return card;
}

static void fill_player_from_message(Player_t *dst, const Player *msg) {
  if (!msg)
    return;

  if (msg->nick)
    snprintf(dst->nick, sizeof(dst->nick), "%s", msg->nick);
  else
    dst->nick[0] = '\0';

  dst->id = (int8_t)msg->id;
  dst->coins = msg->coins;
  dst->in = msg->in;
  dst->winner = msg->winner;
  dst->is_connected = msg->is_connected;
  dst->is_admin = msg->is_admin;

  if (msg->hand) {
    size_t n = msg->hand->n_card < MAX_HAND_SIZE ? msg->hand->n_card : MAX_HAND_SIZE;
    for (size_t i = 0; i < n; ++i) {
      dst->hand.card[i] = card_from_message(msg->hand->card[i]);
    }
  }
}

uint8_t *serialize_game_state(const GameState_t *src, uint32_t *size_out) {
  GameState msg = GAME_STATE__INIT;

  // Pot
  msg.pot = src->pot;
  msg.dealer_id = src->dealer_id;
  msg.round_opener_id = src->round_opener_id;
  msg.at_menu = src->at_menu;
  msg.raises_remaining = src->raises_remaining;
  msg.prev_bet_amount = src->prev_bet_amount;
  msg.player_count = src->player_count;
  msg.winner_declared = src->winner_declared;
  msg.draw_phase = src->draw_phase;

  Player *player_msgs[MAX_PLAYERS];
  struct player_message_builder_t builders[MAX_PLAYERS];

  for (int i = 0; i < MAX_PLAYERS; ++i) {
    fill_player_message(&builders[i], &src->player[i]);
    player_msgs[i] = &builders[i].msg;
  }

  msg.n_player = MAX_PLAYERS;
  msg.player = player_msgs;

  // Serialize to buffer
  *size_out = (uint32_t)game_state__get_packed_size(&msg);
  uint8_t *buffer = malloc(*size_out);
  if (!buffer) {
    *size_out = 0;
    return NULL;
  }

  game_state__pack(&msg, buffer);
  return buffer;
}

bool deserialize_game_state(const uint8_t *data, uint32_t size, GameState_t *out) {
  GameState *msg = game_state__unpack(NULL, size, data);
  if (!msg) {
    dc_log(DC_LOG_ERROR, "Failed to unpack GameState message");
    return false;
  }

  out->pot = msg->pot;
  out->dealer_id = (int8_t)msg->dealer_id;
  out->round_opener_id = (int8_t)msg->round_opener_id;
  out->at_menu = msg->at_menu;
  out->raises_remaining = msg->raises_remaining;
  out->prev_bet_amount = msg->prev_bet_amount;
  out->player_count = (uint8_t)msg->player_count;
  out->winner_declared = msg->winner_declared;
  out->draw_phase = msg->draw_phase;

  size_t n = msg->n_player < MAX_PLAYERS ? msg->n_player : MAX_PLAYERS;
  for (size_t i = 0; i < n; ++i) {
    Player *pmsg = msg->player[i];
    if (!pmsg)
      continue;

    fill_player_from_message(&out->player[i], pmsg);
    /* A player's id is their seat. The client indexes arrays by it, so do not
     * take the peer's word for it. */
    out->player[i].id = (int8_t)i;
  }

  game_state__free_unpacked(msg, NULL);
  return true;
}

uint8_t *serialize_game_settings(const GameSettings_t *src, size_t *size_out) {
  GameSettings msg = GAME_SETTINGS__INIT;

  msg.client_id = src->client_id;
  msg.action_timeout_ms = src->action_timeout_ms;
  msg.end_of_game_timeout_ms = src->end_of_game_timeout_ms;
  msg.n_bet_amounts = src->bet_amount_count;
  msg.bet_amounts = (uint32_t *)src->bet_amounts;
  msg.only_game = src->only_game;
  msg.deuces_rule = src->deuces_rule;

  // Serialize to buffer
  *size_out = game_settings__get_packed_size(&msg);
  uint8_t *buffer = malloc(*size_out);
  if (!buffer) {
    *size_out = 0;
    return NULL;
  }

  game_settings__pack(&msg, buffer);
  return buffer;
}

GameSettings_t deserialize_game_settings(const uint8_t *data, size_t size) {
  GameSettings_t result = {0};

  GameSettings *msg = game_settings__unpack(NULL, size, data);
  if (!msg) {
    dc_log(DC_LOG_ERROR, "Failed to unpack GameSettings message");
    return result;
  }

  result.client_id = (int8_t)msg->client_id;
  result.action_timeout_ms = msg->action_timeout_ms;
  result.end_of_game_timeout_ms = msg->end_of_game_timeout_ms;
  result.bet_amount_count = (uint8_t)msg->n_bet_amounts;
  for (size_t i = 0; i < msg->n_bet_amounts && i < MAX_BET_AMOUNTS; i++)
    result.bet_amounts[i] = msg->bet_amounts[i];
  if (msg->only_game <= UINT8_MAX && find_game_choice_by_type((uint8_t)msg->only_game))
    result.only_game = (uint8_t)msg->only_game;
  if (msg->deuces_rule <= DEUCES_ON)
    result.deuces_rule = (EDeucesRule_t)msg->deuces_rule;

  game_settings__free_unpacked(msg, NULL);
  return result;
}

uint8_t *serialize_hand(const POKEVAL_Hand_9 hand, size_t *size_out) {
  Hand proto_hand = HAND__INIT;
  Card proto_cards[MAX_HAND_SIZE];
  Card *proto_card_ptrs[MAX_HAND_SIZE]; // Array of pointers

  proto_hand.n_card = MAX_HAND_SIZE;
  proto_hand.card = proto_card_ptrs;

  for (size_t i = 0; i < MAX_HAND_SIZE; i++) {
    card__init(&proto_cards[i]);
    proto_cards[i].face_val = hand.card[i].face_val;
    proto_cards[i].suit = hand.card[i].suit;
    proto_card_ptrs[i] = &proto_cards[i]; // Point to each Card
  }

  *size_out = hand__get_packed_size(&proto_hand);
  uint8_t *buffer = malloc(*size_out);
  if (!buffer)
    return NULL;

  hand__pack(&proto_hand, buffer);
  return buffer;
}

POKEVAL_Hand_9 deserialize_hand(const uint8_t *data, size_t size) {
  POKEVAL_Hand_9 result = {0};
  Hand *proto_hand = hand__unpack(NULL, size, data);
  if (!proto_hand)
    return result;

  for (size_t i = 0; i < proto_hand->n_card && i < MAX_HAND_SIZE; i++) {
    result.card[i] = card_from_message(proto_hand->card[i]);
  }

  hand__free_unpacked(proto_hand, NULL);
  return result;
}

uint8_t *serialize_player(const Player_t *src, size_t *size_out) {
  struct player_message_builder_t builder;
  fill_player_message(&builder, src);

  // Serialize to buffer
  *size_out = player__get_packed_size(&builder.msg);
  uint8_t *buffer = malloc(*size_out);
  if (!buffer) {
    *size_out = 0;
    return NULL;
  }

  player__pack(&builder.msg, buffer);
  return buffer;
}

Player_t deserialize_player(const uint8_t *data, size_t size) {
  Player_t result = {0};

  Player *msg = player__unpack(NULL, size, data);
  if (!msg) {
    dc_log(DC_LOG_ERROR, "Failed to unpack Player message");
    return result;
  }

  fill_player_from_message(&result, msg);

  player__free_unpacked(msg, NULL);
  return result;
}

int send_all_tcp(tcpme_socket_t sock, const void *data, size_t length) {
  const uint8_t *buf = (const uint8_t *)data;
  size_t total_sent = 0;

  while (total_sent < length) {
    /* tcpme_send takes an int length; clamp the chunk so a size_t larger than
       INT_MAX can't wrap to a negative/garbage int (the loop just sends the
       remainder on the next pass). */
    size_t remaining = length - total_sent;
    int chunk = remaining > (size_t)INT_MAX ? INT_MAX : (int)remaining;
    int sent = tcpme_send(sock, buf + total_sent, chunk);
    if (sent < 0) {
      dc_log(DC_LOG_WARN, "tcpme_send failed: %s", tcpme_get_error());
      return -1;
    }
    if (sent == 0) {
      dc_log(DC_LOG_WARN, "tcpme_send: connection closed");
      return -1;
    }
    total_sent += sent;
  }

  return 0;
}

int recv_all_tcp(tcpme_socket_t sock, void *buf, size_t len) {
  uint8_t *p = buf;
  size_t total = 0;

  while (total < len) {
    /* Same clamp as send_all_tcp: tcpme_recv takes an int length, so a size_t
       above INT_MAX must not wrap negative; the loop reads the rest next pass. */
    size_t remaining = len - total;
    int chunk = remaining > (size_t)INT_MAX ? INT_MAX : (int)remaining;
    int r = tcpme_recv(sock, p + total, chunk);

    if (r <= 0)
      return -1;

    total += (size_t)r;
  }
  /* All wire messages are far below INT_MAX, but keep the return well-defined
     for a huge len rather than an overflowing (int) cast. */
  return total > (size_t)INT_MAX ? INT_MAX : (int)total;
}

/* A frame is a few bytes and in practice arrives in one segment, so a short
 * deadline is ample for any real client while bounding what a peer that sends
 * part of a frame and stops can cost the loop. It does not remove the stall --
 * that would need per-client accumulation across loop passes -- it caps it at
 * IN_GAME_FRAME_TIMEOUT_MS instead of SOCKET_IO_TIMEOUT_MS (#373). */
int recv_frame_bounded(tcpme_socket_t sock, void *buf, size_t len) {
  tcpme_set_timeout(sock, IN_GAME_FRAME_TIMEOUT_MS);
  int r = recv_all_tcp(sock, buf, len);
  tcpme_set_timeout(sock, SOCKET_IO_TIMEOUT_MS);
  return r;
}

// Eventually some, or most, of the data in the game state struct will be sent
// via opcodes, like what's done for the discard/draw request
ERecvStatus_t recv_game_state(SocketContext_t *socket_context, GameState_t *game_state,
                              ClientState_t *client_state, const int8_t id) {
  /* Loop so that server-initiated ping messages are handled transparently:
   * they are processed and the next message is read without returning to the
   * caller, so callers never need to account for pings in their receive count. */
  for (;;) {
    int result = tcpme_check_sockets(socket_context->set, 0);
    if (result == -1) {
      fputs(tcpme_get_error(), stderr);
      return RECV_ERROR;
    }
    if (result == 0)
      return RECV_NOTHING;

    tcpme_socket_t sock = socket_context->sock;
    if (!tcpme_socket_ready(socket_context->set, sock)) {
      dc_log(DC_LOG_ERROR, "[recv_game_state] sock not ready");
      return RECV_ERROR;
    }

    uint32_t size_net = 0;
    int r_size = recv_all_tcp(sock, &size_net, sizeof(size_net));
    if (r_size != (int)sizeof(size_net)) {
      dc_log(DC_LOG_ERROR, "[recv_game_state] Disconnected while reading game state size (%d).",
             r_size);
      return RECV_ERROR;
    }

    uint32_t size = tcpme_get_be32((const uint8_t *)&size_net);
    /* Every frame must carry at least the 2-byte opcode: the opcode read below
     * (tcpme_get_be16) touches buffer[0..1], so a frame shorter than OPCODE_SIZE
     * would over-read the malloc'd buffer. A hostile peer can send size == 1
     * (recv_all_tcp reads exactly 1 byte, the buffer is 1 byte), so guard the
     * lower bound here -- mirrors registry_recv_frame's check. */
    if (size < OPCODE_SIZE || size > 65536) {
      dc_log(DC_LOG_WARN, "[recv_game_state] Invalid game state size: %u", size);
      return RECV_ERROR;
    }

    uint8_t *buffer = malloc(size);
    if (!buffer) {
      dc_log(DC_LOG_ERROR, "[recv_game_state] Memory allocation failed");
      return RECV_ERROR;
    }

    int r_payload = recv_all_tcp(sock, buffer, size);
    if (r_payload != (int)size) {
      dc_log(DC_LOG_ERROR,
             "[recv_game_state] Disconnected while reading game state payload (got %d, expected "
             "%u). tcpme_get_error(): %s",
             r_payload, size, tcpme_get_error());
      free(buffer);
      return RECV_ERROR;
    }

    uint16_t opcode = tcpme_get_be16(buffer);
    // fprintf(stderr, "opcode: %04X\n", opcode);
    bool transparent = false;
    switch (opcode) {
    case MSG_TURN_ID:
      /* The turn id is one byte past the opcode; a frame that carries only the
       * opcode (size == OPCODE_SIZE) would over-read the buffer. Require the
       * payload byte before reading it -- a hostile peer can send size == 2. */
      if (size < OPCODE_SIZE + 1) {
        dc_log(DC_LOG_WARN, "[recv_game_state] Invalid size for MSG_TURN_ID: %u", size);
        break;
      }
      client_state->turn_id = (int8_t)buffer[2];
      client_state->turn_switch = true;
      break;
    case MSG_BET_CHECK_FOLD:
    case MSG_CALL_RAISE_FOLD:
    case MSG_CALL_COMPLETE_FOLD:
    case MSG_COMPLETE_CHECK_FOLD:
      /* All action prompts carry the amount owed to call (0 for the check
       * variants), so the client can show it by the bet scale (#60). */
      if (size >= OPCODE_SIZE + 4)
        client_state->owed = tcpme_get_be32(buffer + OPCODE_SIZE);
      client_state->action_prompt = size >= OPCODE_SIZE + 5 ? buffer[OPCODE_SIZE + 4] : 0;
      if (opcode == MSG_BET_CHECK_FOLD)
        client_state->bet_check_fold = true;
      else if (opcode == MSG_CALL_RAISE_FOLD)
        client_state->call_raise_fold = true;
      else if (opcode == MSG_CALL_COMPLETE_FOLD)
        client_state->call_complete_fold = true;
      else
        client_state->complete_check_fold = true;
      break;
    case MSG_DRAW_PROMPT:
      if (size != 2) {
        dc_log(DC_LOG_WARN, "[recv_game_state] Invalid size for MSG_DRAW_PROMPT: %u", size);
        break;
      }
      client_state->do_discard_draw = true;
      client_state->n_cards_selected = 0;
      // printf("[recv_game_state] Received %u bytes, server wants discards...\n", size);
      break;

    case MSG_PING_REQUEST: {
      PingRequest *req = ping_request__unpack(NULL, size - 2, buffer + 2);
      if (!req) {
        dc_log(DC_LOG_ERROR, "[PING] Failed to unpack PingRequest");
        break;
      }

      // Prepare PingResponse with same timestamp
      PingResponse resp = PING_RESPONSE__INIT;
      resp.timestamp = req->timestamp;

      size_t len = ping_response__get_packed_size(&resp);
      uint8_t buf[16]; // ample for one uint32 varint field
      ping_response__pack(&resp, buf);

      // Send back response to server
      if (send_message(sock, MSG_PING_RESPONSE, buf, len) < 0) {
        dc_log(DC_LOG_ERROR, "[PING] Failed to send PingResponse");
      }

      ping_request__free_unpacked(req, NULL);
      transparent = true;
    } break;

    case MSG_PING_BROADCAST: {
      PingBroadcast *pb = ping_broadcast__unpack(NULL, size - 2, buffer + 2);
      if (!pb) {
        dc_log(DC_LOG_ERROR, "[PING] Failed to unpack PingBroadcast");
        break;
      }

      // Store ping times by player ID
      for (size_t i = 0; i < pb->n_entries; i++) {
        int player_id = pb->entries[i]->player_id;
        if (player_id >= 0 && player_id < MAX_CLIENTS) {
          client_state->ping_times[player_id] = pb->entries[i]->ping_ms;
          // verbose_printf("[PING] Player %d: %u ms\n", player_id, pb->entries[i]->ping_ms);
        }
      }

      ping_broadcast__free_unpacked(pb, NULL);
      transparent = true;
    } break;

    case MSG_STATUS_MESSAGE: {
      const uint8_t *payload = buffer + OPCODE_SIZE;
      const size_t len = size - OPCODE_SIZE;
      if (len < STATUS_FIXED_SIZE)
        break;
      char nick[SIZEOF_NICK];
      snprintf(nick, sizeof(nick), "%.*s", (int)(len - STATUS_FIXED_SIZE),
               (const char *)payload + STATUS_FIXED_SIZE);
      format_status(client_state->server_status_str, sizeof(client_state->server_status_str),
                    payload[0], nick, tcpme_get_be32(payload + 2), payload[1]);
    } break;

    case MSG_CLOSE_REASON:
      if (size > OPCODE_SIZE) {
        dc_log(DC_LOG_WARN, "Server closed the connection (reason %u)", buffer[OPCODE_SIZE]);
        socket_context->close_reason = close_reason_from_wire(buffer[OPCODE_SIZE]);
      }
      free(buffer);
      return RECV_ERROR;

    case MSG_ACTION_ANNOUNCE: {
      ActionAnnounce *aa = action_announce__unpack(NULL, size - OPCODE_SIZE, buffer + OPCODE_SIZE);
      if (!aa) {
        dc_log(DC_LOG_ERROR, "Failed to unpack ActionAnnounce protobuf");
        break;
      }
      client_state->action_announce_pending = true;
      client_state->action_announce_player = (int8_t)aa->player_id;
      client_state->action_announce_verb = aa->verb;
      client_state->action_announce_amount = aa->amount;
      if (aa->verb == ANNOUNCE_BET || aa->verb == ANNOUNCE_CALLED || aa->verb == ANNOUNCE_RAISED ||
          aa->verb == ANNOUNCE_COMPLETED)
        client_state->play_coin_sound = true;
      action_announce__free_unpacked(aa, NULL);
    } break;

    case MSG_NEW_HAND: {
      if (size < OPCODE_SIZE + 1) { // minimal valid payload: at least opcode + 1 byte of data
        dc_log(DC_LOG_WARN, "Invalid MSG_NEW_HAND payload (too short)");
        break;
      }

      // Unpack protobuf starting after the opcode
      Hand *pb_hand = hand__unpack(NULL, size - OPCODE_SIZE, buffer + OPCODE_SIZE);
      if (!pb_hand) {
        dc_log(DC_LOG_ERROR, "Failed to unpack Hand protobuf");
        break;
      }

      if (pb_hand->n_card == 0 || pb_hand->n_card > MAX_HAND_SIZE) {
        dc_log(DC_LOG_WARN, "Invalid hand size: %zu", pb_hand->n_card);
        hand__free_unpacked(pb_hand, NULL);
        break;
      }

      for (uint32_t i = 0; i < pb_hand->n_card; ++i) {
        game_state->player[id].hand.card[i] = card_from_message(pb_hand->card[i]);
      }

      hand__free_unpacked(pb_hand, NULL);
      break;
    }
    case MSG_GAME_SELECT: {
      GameSelectPayload_t payload = {0};
      get_game_select_payload(buffer, size, id, &payload);
      client_state->game_type = payload.game_type;
      client_state->deuces_wild = payload.deuces_wild;
      client_state->game_choice = find_game_choice_by_type(client_state->game_type);
      break;
    }

    default:
      if (!deserialize_game_state(buffer, size, game_state))
        dc_log(DC_LOG_ERROR,
               "[recv_game_state] unrecognized opcode 0x%04X (size=%u) could not be parsed as "
               "GameState",
               opcode, size);
    }

    free(buffer);
    if (!transparent)
      return RECV_SUCCESS;
  } /* for (;;) */
}

ERecvStatus_t recv_game_settings(tcpme_socket_t client_socket, tcpme_set_t *socket_set,
                                 GameSettings_t *game_settings) {
  int result = tcpme_check_sockets(socket_set, 100);
  if (result == -1) {
    fputs(tcpme_get_error(), stderr);
    return RECV_ERROR;
  }

  if (result == 0) {
    // This output can be particularly useful for debugging tests
    // fputs("[recv_game_state] No activity on socket\n", stderr);
    return RECV_NOTHING;
  }

  if (!tcpme_socket_ready(socket_set, client_socket)) {
    printf("[recv_game_settings] client_socket not ready\n");
    return RECV_ERROR;
  }

  uint32_t size_net = 0;
  int r_size = recv_all_tcp(client_socket, &size_net, sizeof(size_net));
  if (r_size <= 0) {
    dc_log(DC_LOG_ERROR, "[recv_game_settings] Disconnected while reading game state size %d",
           r_size);
    return RECV_ERROR;
  }

  uint32_t size = tcpme_get_be32((const uint8_t *)&size_net);
  if (size == 0 || size > 65536) {
    dc_log(DC_LOG_WARN, "[recv_game_settings] Invalid game settings size: %u", size);
    return RECV_ERROR;
  }

  uint8_t *buffer = malloc(size);
  if (!buffer) {
    dc_log(DC_LOG_ERROR, "[recv_game_settings] Memory allocation failed");
    return RECV_ERROR;
  }

  if (recv_all_tcp(client_socket, buffer, size) <= 0) {
    dc_log(DC_LOG_ERROR, "[recv_game_settings] Disconnected while reading game state payload");
    free(buffer);
    return RECV_ERROR;
  }

  verbose_printf("[recv_game_settings] Received %u bytes, deserializing...\n", size);
  *game_settings = deserialize_game_settings(buffer, size);
  free(buffer);

  /* The client and the bot index arrays by both of these. */
  if (game_settings->client_id < 0 || game_settings->client_id >= MAX_CLIENTS ||
      game_settings->bet_amount_count == 0 || game_settings->bet_amount_count > MAX_BET_AMOUNTS) {
    dc_log(DC_LOG_ERROR, "[recv_game_settings] Invalid settings: client_id %d, %u bet amounts",
           game_settings->client_id, game_settings->bet_amount_count);
    return RECV_ERROR;
  }

  return RECV_SUCCESS;
}

void socket_cleanup(SocketContext_t *socket_context) {
  if (tcpme_del_socket(socket_context->set, socket_context->sock) == -1)
    fputs(tcpme_get_error(), stderr);
  tcpme_free_set(socket_context->set);
  tcpme_close(socket_context->sock);
}

int send_message(tcpme_socket_t sock, uint16_t opcode, const uint8_t *payload, size_t payload_len) {
  if (payload_len > UINT32_MAX - 2)
    return -1;
  uint32_t total_size;
  tcpme_put_be32((uint8_t *)&total_size, (uint32_t)(2 + payload_len));
  uint16_t opcode_be;
  tcpme_put_be16((uint8_t *)&opcode_be, opcode);

  if (send_all_tcp(sock, &total_size, sizeof(total_size)) < 0)
    return -1;

  if (send_all_tcp(sock, &opcode_be, sizeof(opcode_be)) < 0)
    return -1;

  if (payload_len > 0) {
    if (send_all_tcp(sock, payload, payload_len) < 0)
      return -1;
  }

  return 0;
}

/* All zeros is the "I hold no token" value, so it must never match a live hold.
   sodium_is_zero is constant time; that is not required here (the value is the
   client's own) but costs nothing and keeps the comparison uniform. */
bool reconnect_token_is_zero(const unsigned char token[RECONNECT_TOKEN_LEN]) {
  return sodium_is_zero(token, RECONNECT_TOKEN_LEN) == 1;
}

int send_reconnect_token(tcpme_socket_t sock, const unsigned char token[RECONNECT_TOKEN_LEN]) {
  return send_all_tcp(sock, token, RECONNECT_TOKEN_LEN);
}

int recv_reconnect_token(tcpme_socket_t sock, unsigned char out[RECONNECT_TOKEN_LEN]) {
  return recv_all_tcp(sock, out, RECONNECT_TOKEN_LEN) == RECONNECT_TOKEN_LEN ? 0 : -1;
}

int send_protocol_header(tcpme_socket_t sock, uint8_t flags) {
  verbose_puts("Exchanging protocol information...");
  GameProtocolHeader_t hdr = {0};
  snprintf(hdr.magic, sizeof(hdr.magic), "%s", GAME_PROTOCOL_MAGIC);
  tcpme_put_be16((uint8_t *)&hdr.version, GAME_PROTOCOL_VERSION);
  hdr.flags = flags;

  if (send_all_tcp(sock, &hdr, sizeof(hdr)) != 0)
    return -1;

  uint8_t response;
  if (recv_all_tcp(sock, &response, sizeof(response)) <= 0) {
    dc_log(DC_LOG_WARN, "Protocol version mismatch or server closed connection");
    return -1;
  }
  if (response == JOIN_REPLY_VERSION_MISMATCH)
    dc_log(DC_LOG_WARN,
           "Server rejected connection: protocol version mismatch "
           "(client version: %d)",
           GAME_PROTOCOL_VERSION);

  return response;
}

ECloseReason_t close_reason_from_wire(uint8_t value) {
  switch (value) {
  case CLOSE_REASON_SERVER_FULL:
  case CLOSE_REASON_BANNED:
  case CLOSE_REASON_RATE_LIMIT:
  case CLOSE_REASON_TOO_MANY_FROM_IP:
  case CLOSE_REASON_KICKED:
  case CLOSE_REASON_TIMED_OUT:
    return (ECloseReason_t)value;
  default:
    return CLOSE_REASON_NONE;
  }
}

/* Read the frame that follows JOIN_REPLY_REFUSED. */
static ECloseReason_t recv_join_refusal(tcpme_socket_t sock) {
  uint8_t frame[LENGTH_PREFIX_SIZE + OPCODE_SIZE + 1];
  if (recv_all_tcp(sock, frame, sizeof(frame)) != (int)sizeof(frame) ||
      tcpme_get_be32(frame) != OPCODE_SIZE + 1 ||
      tcpme_get_be16(frame + LENGTH_PREFIX_SIZE) != MSG_CLOSE_REASON)
    return CLOSE_REASON_NONE;
  const uint8_t value = frame[sizeof(frame) - 1];
  dc_log(DC_LOG_WARN, "Server refused the connection (reason %u)", value);
  return close_reason_from_wire(value);
}

int authenticate_with_server(tcpme_socket_t sock, const char *password) {
  unsigned char nonce[NONCE_SIZE];
  unsigned char hash[HASH_SIZE];

  if (recv_all_tcp(sock, nonce, NONCE_SIZE) < 0) {
    dc_log(DC_LOG_ERROR, "Failed to receive nonce");
    return -1;
  }

  crypto_hash_sha256_state state;
  crypto_hash_sha256_init(&state);
  crypto_hash_sha256_update(&state, (const unsigned char *)password, strlen(password));
  crypto_hash_sha256_update(&state, nonce, NONCE_SIZE);
  crypto_hash_sha256_final(&state, hash);

  if (send_all_tcp(sock, hash, HASH_SIZE) != 0) {
    dc_log(DC_LOG_ERROR, "Failed to send authentication response");
    return -1;
  }

  return 0;
}

/* End a join that failed, given the server's last answer (a JOIN_REPLY_* value, or
 * -1 if there was none). Always returns false. */
static bool session_failed(SocketContext_t *out, int reply) {
  out->close_reason = CLOSE_REASON_JOIN_FAILED;
  if (reply == JOIN_REPLY_VERSION_MISMATCH) {
    out->close_reason = CLOSE_REASON_VERSION_MISMATCH;
  } else if (reply == JOIN_REPLY_REFUSED) {
    const ECloseReason_t reason = recv_join_refusal(out->sock);
    if (reason != CLOSE_REASON_NONE)
      out->close_reason = reason;
  }
  tcpme_free_set(out->set);
  out->set = NULL;
  tcpme_close(out->sock);
  out->sock = TCPME_INVALID_SOCKET;
  return false;
}

bool start_session(tcpme_socket_t sock, uint8_t flags, SocketContext_t *out) {
  out->sock = sock;
  out->close_reason = CLOSE_REASON_NONE;
  out->set = tcpme_alloc_set(1);
  if (!out->set) {
    dc_log(DC_LOG_ERROR, "Failed to allocate socket set: %s", tcpme_get_error());
    return session_failed(out, -1);
  }
  if (tcpme_add_socket(out->set, sock) != 0)
    fputs("Socket set full\n", stderr);

  const int reply = send_protocol_header(sock, flags);
  if (reply != JOIN_REPLY_OK)
    return session_failed(out, reply);

  uint8_t id[sizeof(out->server_id)];
  if (recv_all_tcp(sock, id, sizeof(id)) != (int)sizeof(id)) {
    dc_log(DC_LOG_ERROR, "Failed to receive the server's id");
    return session_failed(out, -1);
  }
  out->server_id = tcpme_get_be32(id);
  return true;
}

bool claim_seat(SocketContext_t *out, unsigned char token[RECONNECT_TOKEN_LEN]) {
  uint8_t reply;
  if (send_reconnect_token(out->sock, token) != 0 ||
      recv_all_tcp(out->sock, &reply, sizeof(reply)) <= 0 ||
      (reply == JOIN_REPLY_OK && recv_reconnect_token(out->sock, token) != 0)) {
    dc_log(DC_LOG_ERROR, "Failed to exchange reconnect token with server");
    return session_failed(out, -1);
  }
  return reply == JOIN_REPLY_OK || session_failed(out, reply);
}

bool open_session(tcpme_socket_t sock, uint8_t flags, unsigned char token[RECONNECT_TOKEN_LEN],
                  SocketContext_t *out) {
  return start_session(sock, flags, out) && claim_seat(out, token);
}

bool bot_connect(const char *host_str, uint16_t port, const char *nick,
                 unsigned char token[RECONNECT_TOKEN_LEN], SocketContext_t *out) {
  tcpme_socket_t sock = tcpme_connect_timeout(host_str, port, CONNECT_TIMEOUT_MS);
  if (!tcpme_socket_valid(sock)) {
    dc_log(DC_LOG_ERROR, "Failed to connect: %s", tcpme_get_error());
    return false;
  }
  tcpme_set_timeout(sock, SOCKET_IO_TIMEOUT_MS);

  /* Bots never reclaim a seat, so the token that comes back is forgotten. */
  SocketContext_t session = {0};
  const bool opened = open_session(sock, PROTO_FLAG_BOT, token, &session);
  sodium_memzero(token, RECONNECT_TOKEN_LEN);
  if (!opened)
    return false;

  {
    uint16_t len = (uint16_t)strlen(nick);
    uint16_t net_len;
    tcpme_put_be16((uint8_t *)&net_len, len);
    if (send_all_tcp(sock, &net_len, sizeof(net_len)) != 0 || send_all_tcp(sock, nick, len) != 0) {
      dc_log(DC_LOG_ERROR, "Failed to send nick");
      goto fail;
    }
  }

  *out = session;
  return true;

fail:
  socket_cleanup(&session);
  return false;
}

int send_player_action(ClientState_t *client_state, tcpme_socket_t sock, uint8_t action,
                       uint32_t amount) {
  uint8_t payload[6];
  payload[0] = action;
  payload[1] = (amount >> 24) & 0xFF;
  payload[2] = (amount >> 16) & 0xFF;
  payload[3] = (amount >> 8) & 0xFF;
  payload[4] = (amount) & 0xFF;
  payload[5] = client_state->action_prompt;

  static const char *action_names[] = {NULL, "check", "call", "bet", "raise", "fold"};
  if (amount > 0)
    verbose_printf("%s %u\n", action_names[action], amount);
  else
    verbose_puts(action_names[action]);

  client_state->bet_check_fold = false;
  client_state->call_raise_fold = false;

  int rc = send_message(sock, MSG_PLAYER_ACTION, payload, sizeof(payload));
  if (rc != 0)
    fputs("Failed to send action\n", stderr);
  return rc;
}

int send_discards_request_new_cards(tcpme_socket_t sock, const uint8_t *discard_indices,
                                    uint8_t count) {
  if (count > 4)
    return -1;

  uint8_t payload[5] = {0};
  payload[0] = count;
  for (int i = 0; i < 4; ++i)
    payload[1 + i] = (i < count) ? discard_indices[i] : 0xFF;

  int rc = send_message(sock, MSG_DRAW_REQUEST, payload, sizeof(payload));
  if (rc != 0)
    fputs("Failed to send discards\n", stderr);
  return rc;
}
