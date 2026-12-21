#ifndef SENSOR_TEST_H
#define SENSOR_TEST_H

#include "board_driver.h"

// ---------------------------
// Sensor Test Mode Class
// ---------------------------
class SensorTest {
private:
    BoardDriver* boardDriver;
    bool kingsPlaced;              // Pieces were on e1 and e8 at the same time
    unsigned long kingsLiftedSince;
    bool exitRequested;
    // State changes per square since the last printout. A square that keeps
    // changing while nobody touches it has a marginal sensor.
    uint8_t changes[8][8];


    void printChanges();

public:
    SensorTest(BoardDriver* bd);
    void begin();
    void update();
    bool isActive();
    void reset();
    // Leave the sensor test as you end a game: put pieces on e1 and e8 (the
    // kings), then lift both for a moment.
    bool wantsExit() const { return exitRequested; }
};

#endif // SENSOR_TEST_H