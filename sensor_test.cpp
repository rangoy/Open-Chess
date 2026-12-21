#include "sensor_test.h"
#include <Arduino.h>
#include <string.h>

namespace {
// Both king squares empty this long (after both were occupied): leave.
const unsigned long EXIT_LIFT_MS = 1500;
const int KING_RANK_WHITE = 0, KING_RANK_BLACK = 7, KING_FILE = 4;  // e1, e8
}

SensorTest::SensorTest(BoardDriver* bd)
    : boardDriver(bd), kingsPlaced(false), kingsLiftedSince(0), exitRequested(false) {
    memset(changes, 0, sizeof(changes));
}

void SensorTest::begin() {
    Serial.println("Starting Sensor Test Mode...");
    Serial.println("Place pieces on the board to see them light up!");
    Serial.println("This mode continuously displays detected pieces.");
    Serial.println("To leave: put pieces on e1 and e8 (the kings), then lift both.");
    kingsPlaced = false;
    kingsLiftedSince = 0;
    exitRequested = false;
    memset(changes, 0, sizeof(changes));
    
    boardDriver->clearAllLEDs();
}

void SensorTest::update() {
    // Update previous sensor state before reading new state
    boardDriver->updateSensorPrev();
    
    // Read current sensor state
    boardDriver->readSensors();
    
    // Check for piece lifting (transition from present to not present)
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            bool wasPresent = boardDriver->getSensorPrev(row, col);
            bool isPresent = boardDriver->getSensorState(row, col);
            if (wasPresent != isPresent && changes[row][col] < 255) changes[row][col]++;
            
            // Detect piece lift: was present, now not present
            if (wasPresent && !isPresent) {
                char file = 'a' + col;
                int rank = 1 + row;
                
                // Debug output
                Serial.print("Piece lifted: ");
                Serial.print(file);
                Serial.print(rank);
                Serial.print(" (file=");
                Serial.print(file);
                Serial.print(", rank=");
                Serial.print(rank);
                Serial.print(", row=");
                Serial.print(row);
                Serial.print(", col=");
                Serial.print(col);
                Serial.println(")");
            }
        }
    }
    
    // Build the whole frame before sending it: detected pieces white, the
    // rest off. (Clearing with clearAllLEDs() here would send a dark frame
    // every cycle and make the board blink.)
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            if (boardDriver->getSensorState(row, col)) {
                boardDriver->setSquareLED(row, col, 0, 0, 0, 255);
            } else {
                boardDriver->setSquareLED(row, col, 0, 0, 0, 0);
            }
        }
    }
    
    // Exit gesture, as at the end of a game: kings on e1 and e8, then both
    // lifted. Once both were placed, their squares show green.
    bool whiteKing = boardDriver->getSensorState(KING_RANK_WHITE, KING_FILE);
    bool blackKing = boardDriver->getSensorState(KING_RANK_BLACK, KING_FILE);
    if (whiteKing && blackKing && !kingsPlaced) {
        kingsPlaced = true;
        Serial.println("Kings on e1 and e8: lift both to leave the sensor test.");
    }
    if (!kingsPlaced || whiteKing || blackKing) {
        kingsLiftedSince = 0;
    } else if (kingsLiftedSince == 0) {
        kingsLiftedSince = millis();
    } else if (millis() - kingsLiftedSince > EXIT_LIFT_MS && !exitRequested) {
        Serial.println("Leaving sensor test.");
        exitRequested = true;
    }
    if (kingsPlaced) {
        if (whiteKing) boardDriver->setSquareLED(KING_RANK_WHITE, KING_FILE, 0, 255, 0);
        if (blackKing) boardDriver->setSquareLED(KING_RANK_BLACK, KING_FILE, 0, 255, 0);
    }

    // Show the updated LED state
    boardDriver->showLEDs();
    
    // Print board state periodically for debugging
    static unsigned long lastPrint = 0;
    if (millis() - lastPrint > 2000) { // Print every 2 seconds
        boardDriver->printOccupancy();
        printChanges();
        lastPrint = millis();
    }
    
    delay(100); // Small delay to prevent overwhelming the system
}

void SensorTest::printChanges() {
    bool any = false;
    for (int row = 0; row < 8; row++)
        for (int col = 0; col < 8; col++) any |= changes[row][col] > 0;
    if (!any) return;
    // A digit per square: how often it changed in the last two seconds.
    Serial.println("Changes (last 2 s):");
    for (int row = 7; row >= 0; row--) {
        Serial.print(row + 1);
        for (int col = 0; col < 8; col++) {
            int n = changes[row][col];
            Serial.print(' ');
            Serial.print(n == 0 ? '.' : (n > 9 ? '+' : (char)('0' + n)));
        }
        Serial.println();
    }
    Serial.println("  a b c d e f g h");
    memset(changes, 0, sizeof(changes));
}

bool SensorTest::isActive() {
    return true; // Always active once started
}

void SensorTest::reset() {
    boardDriver->clearAllLEDs();
    Serial.println("Sensor test reset - ready for testing!");
}