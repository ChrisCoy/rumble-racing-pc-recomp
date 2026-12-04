#include "rr/platform/fs.h"
#include "rr/platform/input.h"
#include "rr/platform/time.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#define RR_CHECK(cond)                                                                             \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": " #cond "\n";     \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

int main() {
    const auto tmp = std::filesystem::temp_directory_path() / "rr_platform_smoke_test";
    std::filesystem::create_directories(tmp / "DATA" / "OPENING");
    {
        std::ofstream out(tmp / "DATA" / "OPENING" / "TEST.BIN", std::ios::binary);
        out << "RRPC";
    }

    rr::platform::FileSystem fs;
    RR_CHECK(fs.mount_dir(tmp));
    RR_CHECK(fs.exists("\\DATA\\OPENING\\TEST.BIN;1"));
    RR_CHECK(!fs.exists("\\DATA\\OPENING\\MISSING.BIN;1"));

    std::vector<uint8_t> data;
    RR_CHECK(fs.read_all("\\DATA\\OPENING\\TEST.BIN;1", data));
    RR_CHECK(data.size() == 4 && data[0] == 'R' && data[3] == 'C');

    // Case-insensitive, device prefix, forward slashes, no root escape.
    RR_CHECK(fs.exists("cdrom0:\\data\\opening\\test.bin;1"));
    RR_CHECK(fs.exists("/Data/Opening/Test.Bin"));
    RR_CHECK(!fs.exists("\\DATA\\..\\..\\etc"));
    std::filesystem::path real;
    RR_CHECK(fs.resolve("\\data\\opening\\test.bin;1", real));
    RR_CHECK(real.filename() == "TEST.BIN");

    const auto t0 = rr::platform::time_now_micros();
    RR_CHECK(rr::platform::time_now_micros() >= t0);

    rr::platform::Input input;
    RR_CHECK(input.init());
    const auto pad = input.poll(0);
    RR_CHECK(pad.buttons == 0 && pad.steer == 0.0f);
    input.shutdown();

    std::filesystem::remove_all(tmp);
    std::cout << "rr_platform_smoke: PASS\n";
    return 0;
}
