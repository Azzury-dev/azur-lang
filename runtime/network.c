// Role: the C part of std/http and std/websocket, with libcurl.
// Receives: the calls of these two files, declared there with extern "curl": only the
//           programs that import them are linked to libcurl.
// Produces: new strings and arrays, which Azur owns.
//
// Nothing here stops the program: the .azr file checks, then calls error.

// Makes open_memstream and clock_gettime visible.
#define _GNU_SOURCE

#include "runtime.h"

#include <curl/curl.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define USER_AGENT "azur"
#define MAX_REDIRECTS 10L
// For an answer or a message. Without a limit, a server could use all the memory.
#define MAX_RECEIVED (100 * 1024 * 1024)

static String *text_from_c(const char *text) {
    return azur_rt_copy_bytes(text, strlen(text));
}

// --- Common to both ---

static struct curl_slist *add_header(struct curl_slist *list, const char *line) {
    struct curl_slist *longer = curl_slist_append(list, line);
    if (longer == NULL) {
        azur_rt_out_of_memory();
    }
    return longer;
}

// lines contains strings such as "Name: value".
static struct curl_slist *copy_headers(const Array *lines) {
    struct curl_slist *list = NULL;
    String *const *strings = (String *const *)lines->data;
    for (int64_t i = 0; i < lines->length; i++) {
        list = add_header(list, strings[i]->bytes);
    }
    return list;
}

// message receives the details of a failure, and must live as long as curl.
static void set_common_options(CURL *curl, const String *url, struct curl_slist *headers,
                               const char *protocols, double timeout, char *message) {
    message[0] = '\0';
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
    curl_easy_setopt(curl, CURLOPT_URL, &url->bytes[0]);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, protocols); // No file://, for example.
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, protocols);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)(timeout * 1000 + 0.999)); // 0 is no limit.
}

static const char *failure_text(CURLcode code, const char *message) {
    return message[0] != '\0' ? message : curl_easy_strerror(code);
}

// --- std/http ---

// Kept from one request to the next: curl then uses the same connection again.
static CURL *http_handle;

static void free_http_handle(void) {
    curl_easy_cleanup(http_handle);
}

static CURL *reset_http_handle(void) {
    if (http_handle == NULL) {
        http_handle = curl_easy_init();
        if (http_handle == NULL) {
            azur_rt_out_of_memory();
        }
        atexit(free_http_handle);
    }
    curl_easy_reset(http_handle);
    return http_handle;
}

typedef struct {
    FILE *stream;
    size_t length;
} Body;

// Returning another number than count stops curl.
static size_t receive_body(char *bytes, size_t size, size_t count, void *data) {
    Body *body = data;
    body->length += size * count;
    return body->length > MAX_RECEIVED ? 0 : fwrite(bytes, size, count, body->stream);
}

// Called for each line of the headers. After a redirection, only the last answer counts.
static size_t receive_header(char *bytes, size_t size, size_t count, void *headers) {
    size_t length = size * count;
    struct curl_slist **list = headers;
    if (length >= 5 && memcmp(bytes, "HTTP/", 5) == 0) {
        curl_slist_free_all(*list);
        *list = NULL;
    } else if (memchr(bytes, ':', length) != NULL) {
        char *line = strndup(bytes, length);
        if (line == NULL) {
            azur_rt_out_of_memory();
        }
        *list = add_header(*list, line);
        free(line);
    }
    return length;
}

// CURLOPT_CUSTOMREQUEST also changes the requests that follow a redirection. After a POST, they
// must be GETs: it is only used when curl would not find the method by itself.
static void set_method(CURL *curl, const String *method, const String *body) {
    bool is_post = strcmp(method->bytes, "POST") == 0;
    bool has_body = body->length > 0 || is_post || strcmp(method->bytes, "PUT") == 0 ||
                    strcmp(method->bytes, "PATCH") == 0;
    if (has_body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body->length);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, &body->bytes[0]);
    }
    if (strcmp(method->bytes, "HEAD") == 0) {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L); // Otherwise curl would wait for a body.
    } else if (!is_post && (has_body || strcmp(method->bytes, "GET") != 0)) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, &method->bytes[0]);
    }
}

// Status, body, then the headers as "Name: value".
static Array *http_answer(CURL *curl, const char *body, size_t length,
                          const struct curl_slist *headers) {
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    char number[32];
    snprintf(number, sizeof(number), "%ld", status);
    Array *answer = azur_rt_new_array(0, sizeof(String *), true);
    azur_rt_append_string(answer, text_from_c(number));
    azur_rt_append_string(answer, azur_rt_copy_bytes(body, length));
    for (; headers != NULL; headers = headers->next) {
        azur_rt_append_string(answer, text_from_c(headers->data));
    }
    return answer;
}

// If it fails, a single string: the reason.
Array *azur_rt_http_request(const String *method, const String *url, const Array *headers,
                            const String *body, double timeout) {
    char message[CURL_ERROR_SIZE];
    char *received = NULL;
    size_t length = 0;
    struct curl_slist *received_headers = NULL;
    struct curl_slist *sent_headers = copy_headers(headers);
    Body stored = {.stream = open_memstream(&received, &length)};
    if (stored.stream == NULL) {
        azur_rt_out_of_memory();
    }

    CURL *curl = reset_http_handle();
    set_common_options(curl, url, sent_headers, "http,https", timeout, message);
    set_method(curl, method, body);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, MAX_REDIRECTS);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""); // Everything curl can decompress.
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &stored);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, receive_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &received_headers);
    CURLcode code = curl_easy_perform(curl);
    if (fclose(stored.stream) != 0) {
        azur_rt_out_of_memory();
    }

    Array *answer;
    if (code == CURLE_OK) {
        answer = http_answer(curl, received, length, received_headers);
    } else {
        const char *reason = stored.length > MAX_RECEIVED ? "the answer exceeds 100 MB"
                                                          : failure_text(code, message);
        answer = azur_rt_new_array(0, sizeof(String *), true);
        azur_rt_append_string(answer, text_from_c(reason));
    }
    curl_easy_reset(curl); // It must not keep the address of what follows.
    curl_slist_free_all(sent_headers);
    curl_slist_free_all(received_headers);
    free(received);
    return answer;
}

// --- std/websocket ---

#define CLOSED_WITHOUT_CODE 1005 // Numbers of the WebSocket standard, never sent.
#define CLOSED_ABNORMALLY 1006
#define TOO_BIG 1009
#define SEND_TIMEOUT 30.0
#define CLOSE_TIMEOUT 1.0

typedef struct {
    char *bytes;
    size_t length;
    size_t capacity;
} Buffer;

// Seen from Azur, a table: it is freed like the others, even if close was forgotten.
typedef struct {
    Object object;
    int64_t unused; // The field that Azur sees: see Handle in websocket.azr.
    CURL *curl; // NULL once closed.
    struct curl_slist *headers;
    char message[CURL_ERROR_SIZE];
    Buffer data;    // Message being received, perhaps in several calls.
    Buffer control; // The same for a ping or a close, which can arrive in the middle.
    int64_t close_code; // 0 as long as it is open.
} Connection;

static void append(Buffer *buffer, const char *bytes, size_t length) {
    if (length > buffer->capacity - buffer->length) {
        size_t capacity = 2 * (buffer->length + length);
        char *larger = realloc(buffer->bytes, capacity);
        if (larger == NULL) {
            azur_rt_out_of_memory();
        }
        buffer->bytes = larger;
        buffer->capacity = capacity;
    }
    if (length > 0) {
        memcpy(buffer->bytes + buffer->length, bytes, length);
        buffer->length += length;
    }
}

static void disconnect(Connection *connection, int64_t close_code) {
    if (connection->curl != NULL) {
        curl_easy_cleanup(connection->curl);
        curl_slist_free_all(connection->headers);
        connection->curl = NULL;
        connection->headers = NULL;
        connection->close_code = close_code;
    }
}

// Of the type Destroy.
static void destroy_connection(Object *object, Object **dead) {
    (void)dead;
    Connection *connection = (Connection *)object;
    disconnect(connection, CLOSED_ABNORMALLY);
    free(connection->data.bytes);
    free(connection->control.bytes);
}

static double now(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

// Waits until the connection can be read (POLLIN) or written (POLLOUT). A negative deadline
// is infinitely far. Returns false if it is over.
static bool wait_for(const Connection *connection, short event, double deadline) {
    curl_socket_t socket = CURL_SOCKET_BAD;
    curl_easy_getinfo(connection->curl, CURLINFO_ACTIVESOCKET, &socket);
    struct pollfd descriptor = {.fd = socket, .events = event};
    double left = deadline < 0 ? 3600 : deadline - now();
    if (left <= 0) {
        left = 0;
    } else if (left > 3600) {
        left = 3600; // poll counts in an int. The caller asks again.
    }
    int ready = poll(&descriptor, 1, (int)(left * 1000 + 0.999));
    return ready != 0 || deadline < 0 || now() < deadline;
}

// Is it a table created here? A program can write one with the same fields.
bool azur_rt_websocket_is_real(const Object *object) {
    return object->destroy == destroy_connection;
}

// To read message after a failure.
String *azur_rt_websocket_error(const Connection *connection) {
    return text_from_c(connection->message);
}

bool azur_rt_websocket_is_open(const Connection *connection) {
    return connection->curl != NULL;
}

int64_t azur_rt_websocket_close_code(const Connection *connection) {
    return connection->close_code;
}

// The connection is closed if it failed.
Connection *azur_rt_websocket_connect(const String *url, const Array *headers,
                                      double timeout) {
    Connection *connection =
        (Connection *)azur_rt_new_object(sizeof(Connection), destroy_connection);
    memset((char *)connection + sizeof(Object), 0, sizeof(Connection) - sizeof(Object));
    connection->curl = curl_easy_init();
    if (connection->curl == NULL) {
        azur_rt_out_of_memory();
    }
    connection->headers = copy_headers(headers);
    set_common_options(connection->curl, url, connection->headers, "ws,wss", timeout,
                       connection->message);
    curl_easy_setopt(connection->curl, CURLOPT_CONNECT_ONLY, 2L); // Then curl_ws_... calls.
    // See answer_ping. curl would stay in curl_ws_recv as long as pings arrive.
    curl_easy_setopt(connection->curl, CURLOPT_WS_OPTIONS, CURLWS_NOAUTOPONG);
    CURLcode code = curl_easy_perform(connection->curl);
    if (code != CURLE_OK) {
        const char *reason = failure_text(code, connection->message);
        memmove(connection->message, reason, strlen(reason) + 1);
        disconnect(connection, CLOSED_ABNORMALLY);
    }
    return connection;
}

// timeout is the longest time without any progress.
static bool send_frame(Connection *connection, const char *bytes, size_t length,
                       unsigned flags, double timeout) {
    double deadline = now() + timeout;
    bool is_first = true;
    while (is_first || length > 0) { // An empty message is also sent.
        size_t sent = 0;
        CURLcode code = curl_ws_send(connection->curl, bytes, length, &sent, 0, flags);
        if (code == CURLE_AGAIN) {
            if (!wait_for(connection, POLLOUT, deadline)) {
                return false;
            }
            continue;
        }
        if (code != CURLE_OK) {
            return false;
        }
        deadline = now() + timeout;
        bytes += sent;
        length -= sent;
        is_first = false;
    }
    return true;
}

// Returns false if the connection is lost.
bool azur_rt_websocket_send(Connection *connection, const String *text) {
    bool success = send_frame(connection, text->bytes, (size_t)text->length, CURLWS_TEXT,
                              SEND_TIMEOUT);
    if (!success) {
        disconnect(connection, CLOSED_ABNORMALLY);
    }
    return success;
}

// Reads until the other side closes too. If we left messages unread, Linux would cut the
// connection, and the last ones we sent could be lost.
static void wait_for_close(Connection *connection) {
    double deadline = now() + CLOSE_TIMEOUT;
    char bytes[16 * 1024];
    while (now() < deadline) {
        size_t length = 0;
        const struct curl_ws_frame *frame = NULL;
        CURLcode code =
            curl_ws_recv(connection->curl, bytes, sizeof(bytes), &length, &frame);
        if (code == CURLE_AGAIN) {
            wait_for(connection, POLLIN, deadline);
        } else if (code != CURLE_OK || frame == NULL || (frame->flags & CURLWS_CLOSE)) {
            return;
        }
    }
}

// code is between 0 and 65535.
void azur_rt_websocket_close(Connection *connection, int64_t code) {
    if (connection->curl != NULL) {
        char bytes[] = {(char)(code >> 8), (char)code};
        if (send_frame(connection, bytes, sizeof(bytes), CURLWS_CLOSE, CLOSE_TIMEOUT)) {
            wait_for_close(connection);
        }
        disconnect(connection, code);
    }
}

// The other side closes: it expects the same frame in return.
static void answer_close(Connection *connection) {
    const Buffer *control = &connection->control;
    int64_t code = CLOSED_WITHOUT_CODE;
    if (control->length >= 2) {
        const unsigned char *bytes = (const unsigned char *)control->bytes;
        code = bytes[0] << 8 | bytes[1];
        code = code < 1000 ? CLOSED_WITHOUT_CODE : code; // Not a code of the standard.
    }
    send_frame(connection, control->bytes, control->length >= 2 ? 2 : 0, CURLWS_CLOSE,
               CLOSE_TIMEOUT);
    disconnect(connection, code);
}

// The other side checks that we are still there: it expects the same text in return.
static void answer_ping(Connection *connection) {
    // If it does not read, waiting would block receive. The standard allows to answer only
    // the last ping.
    if (wait_for(connection, POLLOUT, 0) &&
        !send_frame(connection, connection->control.bytes, connection->control.length,
                    CURLWS_PONG, SEND_TIMEOUT)) {
        disconnect(connection, CLOSED_ABNORMALLY);
    }
    connection->control.length = 0;
}

// Stores what was received. Returns true if a whole message is in data.
static bool store(Connection *connection, const char *bytes, size_t length,
                  const struct curl_ws_frame *frame) {
    bool is_end = frame->bytesleft == 0;
    if (frame->flags & CURLWS_CLOSE) {
        append(&connection->control, bytes, length);
        if (is_end) {
            answer_close(connection);
        }
        return false;
    }
    if (frame->flags & CURLWS_PING) {
        append(&connection->control, bytes, length);
        if (is_end) {
            answer_ping(connection);
        }
        return false;
    }
    if (frame->flags & (CURLWS_TEXT | CURLWS_BINARY)) {
        if (connection->data.length + length > MAX_RECEIVED) {
            azur_rt_websocket_close(connection, TOO_BIG);
            return false;
        }
        append(&connection->data, bytes, length);
        return is_end && !(frame->flags & CURLWS_CONT);
    }
    return false; // A pong.
}

// The next message. NULL if none came in time, or if the connection is closed. A negative
// timeout waits forever.
String *azur_rt_websocket_receive(Connection *connection, double timeout) {
    double deadline = timeout < 0 ? -1 : now() + timeout;
    char bytes[16 * 1024];
    while (connection->curl != NULL) {
        size_t length = 0;
        const struct curl_ws_frame *frame = NULL;
        CURLcode code =
            curl_ws_recv(connection->curl, bytes, sizeof(bytes), &length, &frame);
        if (code == CURLE_AGAIN) {
            if (!wait_for(connection, POLLIN, deadline)) {
                return NULL;
            }
        } else if (code != CURLE_OK || frame == NULL) {
            disconnect(connection, CLOSED_ABNORMALLY);
        } else if (store(connection, bytes, length, frame)) {
            String *message =
                azur_rt_copy_bytes(connection->data.bytes, connection->data.length);
            connection->data.length = 0;
            return message;
        } else if (deadline >= 0 && now() > deadline) {
            return NULL; // The server sends without stopping, but never a whole message.
        }
    }
    return NULL;
}
