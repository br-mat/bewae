#include "BoardProfiles.h"
#include "GpioIrrigationBoard.h"
#include <array>
#include <cassert>
#include <utility>
#include <vector>

static std::array<int, 40> levels;
static std::vector<std::pair<int, int>> writes;
static std::vector<std::pair<int, int>> modes;
static std::vector<uint8_t> shifted;
static bool checkStartupLevels;

void pinMode(int pin, int mode) {
    if (checkStartupLevels && mode == OUTPUT) {
        assert(levels[pin] == LOW);
    }
    modes.emplace_back(pin, mode);
}

void digitalWrite(int pin, int level) {
    levels[pin] = level;
    writes.emplace_back(pin, level);
}

int gpio_set_level(gpio_num_t pin, int level) {
    digitalWrite(pin, level);
    return 0;
}

void shiftOut(int, int, int order, uint8_t value) {
    assert(order == MSBFIRST);
    shifted.push_back(value);
}

int analogRead(int pin) { return pin == 34 ? 1720 : 600; }
void delay(unsigned long) {}
void delayMicroseconds(unsigned int) {}

static void testGpioBoard() {
    GpioIrrigationBoard board;
    levels.fill(-1);
    checkStartupLevels = true;
    board.begin();
    checkStartupLevels = false;
    assert((modes == std::vector<std::pair<int, int>>{
        {25, OUTPUT}, {26, OUTPUT}, {27, OUTPUT}, {32, OUTPUT}}));
    assert(board.outputCount() == 4);
    assert(!board.hasRtc && !board.hasBme280 && board.oneWirePin < 0);
    assert(board.readAnalog(34) == 1720);
    assert(board.readAnalog(18) < 0 && board.readAnalog(290) < 0);
    assert(board.readMux(0) < 0);

    const int valves[] = {26, 27, 32};
    for (unsigned zone = 0; zone < 3; ++zone) {
        writes.clear();
        board.applyOutputs(1u | (1u << (zone + 1)));
        assert(levels[25] == HIGH && writes.back() == std::make_pair(25, HIGH));
        for (unsigned i = 0; i < 3; ++i) {
            assert(levels[valves[i]] == (i == zone ? HIGH : LOW));
        }

        writes.clear();
        board.prepareSleep();
        assert(levels[25] == LOW && writes.front() == std::make_pair(25, LOW));
        for (int valve : valves) assert(levels[valve] == LOW);
    }
}

static void testShiftRegisterBoards() {
    Helper_config1_Board5v5 board5;
    Helper_config1_Board1v3838 board1;
    modes.clear();
    writes.clear();
    levels.fill(LOW);
    board1.begin();
    assert(modes.back() == std::make_pair(39, INPUT));
    for (const auto& mode : modes) {
        if (mode.first == 39) assert(mode.second == INPUT);
    }
    assert(board1.checkAnalogPin(39) && !board1.checkAnalogPin(295));
    assert(board1.readMux(-1) < 0 && board1.readMux(16) < 0);
    assert(board5.checkAnalogPin(34) && !board5.checkAnalogPin(18));

    for (Board* board : std::array<Board*, 2>{&board1, &board5}) {
        shifted.clear();
        assert(board->outputCount() == 16);
        board->applyOutputs(0x0102);
        board->applyOutputs(0);
        const std::vector<uint8_t> expected = INVERT_SHIFTOUT
            ? std::vector<uint8_t>{0xfe, 0xfd, 0xff, 0xff}
            : std::vector<uint8_t>{0x01, 0x02, 0, 0};
        assert(shifted == expected);
    }
}

int main() {
    testGpioBoard();
    testShiftRegisterBoards();
}
