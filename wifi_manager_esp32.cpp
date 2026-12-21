#include "wifi_manager_esp32.h"
#include "wifi_html_templates.h"
#include "crash_logger.h"
#include "json_util.h"
#include <Arduino.h>
#include <Preferences.h>
#include "arduino_secrets.h"
#include "wifi_power.h"

namespace {
const char* PREFS_NAMESPACE = "openchess";
}

WiFiManagerESP32::WiFiManagerESP32()
    : server(AP_PORT),
      game(nullptr),
      board(nullptr),
      modeName("selection"),
      gameActive(false),
      pendingRequest(Request::None),
      requestedWhite(PLAYER_HUMAN),
      requestedBlack(PLAYER_HUMAN) {}

void WiFiManagerESP32::attach(UnifiedChessGame* g, BoardDriver* b) {
    game = g;
    board = b;
}

void WiFiManagerESP32::setMode(const char* name, bool active) {
    modeName = name;
    gameActive = active && game != nullptr;
}

WiFiManagerESP32::Request WiFiManagerESP32::takeRequest(PlayerType& white, PlayerType& black) {
    Request r = pendingRequest;
    pendingRequest = Request::None;
    white = requestedWhite;
    black = requestedBlack;
    return r;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

void WiFiManagerESP32::begin() {
    Serial.println("=== Starting OpenChess WiFi Manager (ESP32) ===");

    // Access point first: it is always available, also without a network.
    WiFi.mode(WIFI_AP_STA);
    if (!WiFi.softAP(AP_SSID, AP_PASSWORD)) {
        Serial.println("ERROR: Failed to create Access Point!");
    }
    applyWiFiTxPower();  // See wifi_power.h

    // Join a network: credentials saved from the web page win over
    // arduino_secrets.h.
    loadCredentials();
    String ssid = savedSSID.length() > 0 ? savedSSID : String(SECRET_SSID);
    String pass = savedSSID.length() > 0 ? savedPassword : String(SECRET_PASS);
    bool connected = ssid.length() > 0 && connectToWiFi(ssid, pass);
    wasConnected = connected;

    Serial.println("=== WiFi Connection Information ===");
    Serial.print("Access Point: ");
    Serial.print(AP_SSID);
    Serial.print(" (password ");
    Serial.print(AP_PASSWORD);
    Serial.print(") at http://");
    Serial.println(WiFi.softAPIP());
    if (connected) {
        Serial.print("Connected to ");
        Serial.print(WiFi.SSID());
        Serial.print(", web interface at http://");
        Serial.println(WiFi.localIP());
    } else {
        Serial.println("Not connected to a WiFi network (bot play needs internet).");
    }

    // Static files of the single page app. The page links them with a hash
    // of their content (?v=...), so they can be cached for long: a new
    // version gets a new URL.
    server.on("/spa.css", HTTP_GET, [this]() {
        server.sendHeader("Cache-Control", "max-age=31536000, immutable");
        server.send(200, "text/css", WiFiHTMLTemplates::generateSPACSS());
    });
    server.on("/spa.js", HTTP_GET, [this]() {
        server.sendHeader("Cache-Control", "max-age=31536000, immutable");
        server.send(200, "application/javascript", WiFiHTMLTemplates::generateSPAJS());
    });

    // JSON API
    server.on("/api/state", HTTP_GET, [this]() { handleState(); });
    server.on("/api/edit-mode", HTTP_POST, [this]() { handleEditMode(); });
    server.on("/api/position", HTTP_POST, [this]() { handlePosition(); });
    server.on("/api/undo", HTTP_POST, [this]() { handleUndo(); });
    server.on("/api/move", HTTP_POST, [this]() { handleMove(); });
    server.on("/api/players", HTTP_POST, [this]() { handlePlayers(); });
    server.on("/api/game", HTTP_POST, [this]() { handleGame(); });
    server.on("/api/wifi", HTTP_GET, [this]() { handleGetWiFi(); });
    server.on("/api/wifi", HTTP_POST, [this]() { handleSetWiFi(); });
    server.on("/api/leds", HTTP_GET, [this]() { handleGetLeds(); });
    server.on("/api/leds", HTTP_POST, [this]() { handleSetLeds(); });
    server.on("/crash-logs", HTTP_GET, [this]() { handleCrashLogs(); });

    // Older endpoint names
    server.on("/api/board", HTTP_GET, [this]() { handleState(); });
    server.on("/api/board-edit", HTTP_POST, [this]() { handlePosition(); });
    server.on("/api/undo-move", HTTP_POST, [this]() { handleUndo(); });
    server.on("/api/gameselect", HTTP_POST, [this]() { handleGame(); });

    // Everything else is the single page app (client-side routing).
    server.onNotFound([this]() {
        server.sendHeader("Cache-Control", "no-cache");  // Always the page of this firmware
        server.send(200, "text/html", WiFiHTMLTemplates::generateSPAHTML());
    });

    server.begin();
    Serial.println("Web server started on port 80");
}

void WiFiManagerESP32::handleClient() {
    server.handleClient();
    keepConnected();
}

// Reconnects when the network connection drops (weak signal, router
// restart). The access point keeps running meanwhile.
void WiFiManagerESP32::keepConnected() {
    if (millis() - lastWiFiCheck < WIFI_CHECK_INTERVAL_MS) return;
    lastWiFiCheck = millis();
    bool connected = WiFi.status() == WL_CONNECTED;
    if (connected != wasConnected) {
        Serial.println(connected ? "WiFi connection restored" : "WiFi connection lost");
        if (connected) {
            Serial.print("IP address: ");
            Serial.println(WiFi.localIP());
        }
        wasConnected = connected;
        if (!connected && raiseWiFiTxPowerAfterDrop()) {
            Serial.println("WiFi transmit power raised to 19.5 dBm");
        }
    }
    if (!connected && WiFi.SSID().length() > 0) {
        Serial.println("Reconnecting to WiFi...");
        WiFi.reconnect();
    }
}

// ---------------------------------------------------------------------------
// WiFi
// ---------------------------------------------------------------------------

bool WiFiManagerESP32::connectToWiFi(const String& ssid, const String& password) {
    Serial.print("Connecting to WiFi network ");
    Serial.println(ssid);
    WiFi.mode(WIFI_AP_STA);  // Keep the access point running
    WiFi.disconnect();
    WiFi.begin(ssid.c_str(), password.c_str());
    applyWiFiTxPower();

    for (int attempt = 0; attempt < 20 && WiFi.status() != WL_CONNECTED; attempt++) delay(500);

    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Failed to connect to WiFi");
        return false;
    }
    Serial.print("Connected, IP address: ");
    Serial.println(WiFi.localIP());
    return true;
}

bool WiFiManagerESP32::isConnectedToWiFi() {
    return WiFi.status() == WL_CONNECTED;
}

void WiFiManagerESP32::loadCredentials() {
    Preferences prefs;
    if (!prefs.begin(PREFS_NAMESPACE, true)) return;
    savedSSID = prefs.getString("ssid", "");
    savedPassword = prefs.getString("pass", "");
    if (board) board->setBrightness(prefs.getUChar("led", 100));
    prefs.end();
}

void WiFiManagerESP32::saveCredentials() {
    Preferences prefs;
    if (!prefs.begin(PREFS_NAMESPACE, false)) return;
    prefs.putString("ssid", savedSSID);
    prefs.putString("pass", savedPassword);
    prefs.end();
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

String WiFiManagerESP32::body() {
    if (server.hasArg("plain")) return server.arg("plain");
    // Sent without a JSON content type: the server parsed the body as a
    // form, and the JSON text ended up as the first argument's name.
    if (server.args() > 0 && server.argName(0).startsWith("{")) {
        String text = server.argName(0);
        if (server.arg(0).length() > 0) text += "=" + server.arg(0);
        return text;
    }
    return String();
}

void WiFiManagerESP32::sendJson(int code, const String& json) {
    server.sendHeader("Cache-Control", "no-store");
    server.send(code, "application/json", json);
}

void WiFiManagerESP32::sendResult(bool success, const char* message) {
    String out = "{\"success\":";
    out += success ? "true" : "false";
    out += ",\"message\":";
    json::appendString(out, message);
    out += "}";
    sendJson(success ? 200 : 400, out);
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------

void WiFiManagerESP32::handleState() {
    String out;
    out.reserve(1200);
    if (gameActive) {
        game->writeStatusJson(out);
    } else {
        out += "{\"valid\":false,\"mode\":";
        json::appendString(out, modeName);
        if (board) {
            // Sensor readings, one character per square (a1..h8).
            uint64_t occupancy = board->getOccupancy();
            out += ",\"occupancy\":\"";
            for (int sq = 0; sq < 64; sq++) out += (occupancy >> sq) & 1 ? '1' : '0';
            out += "\"";
        }
        out += "}";
    }
    sendJson(200, out);
}

void WiFiManagerESP32::handleEditMode() {
    if (!gameActive) return sendResult(false, "No game running");
    bool on = false;
    if (!json::getBool(body().c_str(), "on", on)) return sendResult(false, "Expected {\"on\":true|false}");
    game->setEditMode(on);
    sendResult(true, on ? "Edit mode on" : "Edit mode off");
}

void WiFiManagerESP32::handlePosition() {
    if (!gameActive) return sendResult(false, "No game running");
    String request = body();
    const char* error = "Invalid request";
    bool ok = false;

    char fen[100];
    if (json::getString(request.c_str(), "fen", fen, sizeof(fen))) {
        ok = game->loadFEN(fen, &error);
    } else {
        error = "Expected {\"fen\":\"...\"}";
    }
    sendResult(ok, ok ? "Position set. Arrange the pieces as shown on the board." : error);
}

void WiFiManagerESP32::handleUndo() {
    if (!gameActive) return sendResult(false, "No game running");
    bool ok = game->undoLastMove();
    sendResult(ok, ok ? "Move undone. Put the pieces back as shown on the board." : "No moves to undo");
}

void WiFiManagerESP32::handleMove() {
    if (!gameActive) return sendResult(false, "No game running");
    char uci[8];
    if (!json::getString(body().c_str(), "uci", uci, sizeof(uci))) return sendResult(false, "Expected {\"uci\":\"e2e4\"}");
    const char* error = "Illegal move";
    bool ok = game->submitWebMove(uci, &error);
    sendResult(ok, ok ? "Now make the move on the board" : error);
}

void WiFiManagerESP32::handlePlayers() {
    if (!gameActive) return sendResult(false, "No game running");
    String request = body();
    long white = game->getWhitePlayer(), black = game->getBlackPlayer();
    json::getInt(request.c_str(), "white", white);
    json::getInt(request.c_str(), "black", black);
    if (white < PLAYER_HUMAN || white > PLAYER_WEB || black < PLAYER_HUMAN || black > PLAYER_WEB)
        return sendResult(false, "Expected {\"white\":0-4,\"black\":0-4}");
    game->setPlayers((PlayerType)white, (PlayerType)black);
    sendResult(true, "Players changed");
}

void WiFiManagerESP32::handleGame() {
    String request = body();
    char mode[16] = "";
    json::getString(request.c_str(), "mode", mode, sizeof(mode));
    long legacy = 0;
    if (json::getInt(request.c_str(), "gamemode", legacy) && legacy == 4) strcpy(mode, "sensor-test");

    if (strcmp(mode, "sensor-test") == 0) {
        pendingRequest = Request::SensorTest;
        return sendResult(true, "Starting sensor test");
    }
    if (strcmp(mode, "menu") == 0) {
        pendingRequest = Request::Menu;
        return sendResult(true, "Back to the game selection");
    }

    long white = -1, black = -1;
    if (!json::getInt(request.c_str(), "white", white) || !json::getInt(request.c_str(), "black", black) ||
        white < PLAYER_HUMAN || white > PLAYER_WEB || black < PLAYER_HUMAN || black > PLAYER_WEB) {
        return sendResult(false, "Expected {\"white\":0-4,\"black\":0-4}");
    }
    requestedWhite = (PlayerType)white;
    requestedBlack = (PlayerType)black;
    pendingRequest = Request::NewGame;
    sendResult(true, "Starting a new game");
}

void WiFiManagerESP32::handleGetLeds() {
    String out = "{\"brightness\":";
    out += String(board ? board->getBrightness() : 100);
    out += "}";
    sendJson(200, out);
}

void WiFiManagerESP32::handleSetLeds() {
    long percent = 0;
    if (!board) return sendResult(false, "No LEDs");
    if (!json::getInt(body().c_str(), "brightness", percent) || percent < 0 || percent > 100)
        return sendResult(false, "Expected {\"brightness\":0-100}");
    board->setBrightness((uint8_t)percent);
    Preferences prefs;
    if (prefs.begin(PREFS_NAMESPACE, false)) {
        prefs.putUChar("led", (uint8_t)percent);
        prefs.end();
    }
    sendResult(true, "Brightness saved");
}

void WiFiManagerESP32::handleGetWiFi() {
    String out = "{\"connected\":";
    bool connected = isConnectedToWiFi();
    out += connected ? "true" : "false";
    out += ",\"ssid\":";
    json::appendString(out, connected ? WiFi.SSID().c_str() : savedSSID.c_str());
    out += ",\"ip\":";
    json::appendString(out, connected ? WiFi.localIP().toString().c_str() : "");
    out += ",\"rssi\":";
    out += String(connected ? WiFi.RSSI() : 0);
    out += ",\"apSsid\":";
    json::appendString(out, AP_SSID);
    out += ",\"apIp\":";
    json::appendString(out, WiFi.softAPIP().toString().c_str());
    out += ",\"saved\":";
    out += savedSSID.length() > 0 ? "true" : "false";
    out += "}";
    sendJson(200, out);
}

void WiFiManagerESP32::handleSetWiFi() {
    String request = body();
    char ssid[33], password[65];
    if (!json::getString(request.c_str(), "ssid", ssid, sizeof(ssid)) || ssid[0] == '\0')
        return sendResult(false, "Enter the network name");
    if (!json::getString(request.c_str(), "password", password, sizeof(password))) password[0] = '\0';

    bool connected = connectToWiFi(ssid, password);
    if (!connected) return sendResult(false, "Could not connect. Check the name and password.");
    savedSSID = ssid;
    savedPassword = password;
    saveCredentials();
    String message = "Connected. The board is also reachable at http://" + WiFi.localIP().toString();
    sendResult(true, message.c_str());
}

void WiFiManagerESP32::handleCrashLogs() {
    CrashLogger* logger = getCrashLogger();
    if (!logger) {
        server.send(200, "text/plain", "Crash logger not available");
        return;
    }
    if (server.hasArg("clear") && server.arg("clear") == "1") {
        logger->clearLogs();
        server.sendHeader("Location", "/crash-logs");
        server.send(303);
        return;
    }
    server.send(200, "text/html", logger->generateCrashLogsHTML());
}
