#include "minitest.h"

#include "Arduino.h"
#include "board_driver.h"
#include "chess_position.h"
#include "hardware_sim.h"
#include "sensor_test.h"

namespace {
uint64_t bit(const char* name) { return 1ULL << chess::parseSquare(name); }
}

namespace {
// update() itself waits 100 ms per call.
void runFor(SensorTest& test, int ms) {
    for (int t = 0; t < ms; t += 100) test.update();
}
}

TEST_CASE("sensor test: placing then lifting both kings leaves it") {
    hostSetMillis(1000);
    hw::setOccupancy(0);
    BoardDriver driver;
    driver.begin();
    SensorTest test(&driver);
    test.begin();

    // The old gesture (four centre squares) no longer leaves.
    hw::setOccupancy(bit("d4") | bit("e4") | bit("d5") | bit("e5"));
    runFor(test, 3000);
    CHECK(!test.wantsExit());

    // Empty king squares alone are not enough: the kings must be placed first.
    hw::setOccupancy(0);
    runFor(test, 3000);
    CHECK(!test.wantsExit());

    // One king placed and lifted: nothing.
    hw::setOccupancy(bit("e1"));
    runFor(test, 500);
    hw::setOccupancy(0);
    runFor(test, 3000);
    CHECK(!test.wantsExit());

    hw::setOccupancy(bit("e1") | bit("e8") | bit("d5"));
    runFor(test, 500);
    CHECK(!test.wantsExit());
    hw::setOccupancy(bit("e8") | bit("d5"));  // One lifted
    runFor(test, 3000);
    CHECK(!test.wantsExit());
    hw::setOccupancy(bit("d5"));  // Both lifted
    runFor(test, 1000);
    CHECK(!test.wantsExit());  // Not long enough yet
    runFor(test, 1000);
    CHECK(test.wantsExit());

    test.begin();  // Starting again clears the request
    CHECK(!test.wantsExit());
}
