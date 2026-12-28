#include <Frigga/Diagnostics/RuntimeDiagnostics.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/resource.h>
#endif

TEST(RuntimeDiagnostics, WritesChromeTrace)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga-test-trace.json";
    {
        fg::FrameProfiler profiler(path);
        profiler.Record("test-frame", std::chrono::milliseconds(1));
    }

    std::ifstream file(path);
    const std::string trace((std::istreambuf_iterator<char>(file)), {});
    EXPECT_NE(trace.find("\"traceEvents\""), std::string::npos);
    EXPECT_NE(trace.find("test-frame"), std::string::npos);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(RuntimeDiagnostics, DescribesCrashSignals)
{
    EXPECT_NE(std::string(fg::CrashReporter::DescribeSignal(SIGFPE)).find("SIGFPE"),
              std::string::npos);
    EXPECT_NE(std::string(fg::CrashReporter::DescribeSignal(SIGSEGV)).find("SIGSEGV"),
              std::string::npos);
    EXPECT_NE(std::string(fg::CrashReporter::DescribeSignal(SIGABRT)).find("SIGABRT"),
              std::string::npos);
    EXPECT_NE(std::string(fg::CrashReporter::DescribeSignal(SIGILL)).find("SIGILL"),
              std::string::npos);
}

TEST(RuntimeDiagnostics, AcceptsCrashContextAndBreadcrumbs)
{
    EXPECT_NO_THROW(fg::CrashReporter::SetContext("test_key", "test_value"));
    EXPECT_NO_THROW(fg::CrashReporter::AddBreadcrumb("test breadcrumb"));
}

#if defined(__unix__) || defined(__APPLE__)
TEST(RuntimeDiagnosticsDeathTest, CrashStillEndsByTheSignalSoACoreCanBeWritten)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga-test-crash.log";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    EXPECT_EXIT(
        {
            // The test crashes on purpose: no core dump from it.
            rlimit noCore = {};
            setrlimit(RLIMIT_CORE, &noCore);
            fg::CrashReporter::Install(path);
            std::raise(SIGSEGV);
        },
        ::testing::KilledBySignal(SIGSEGV), "");

    std::ifstream file(path);
    const std::string report((std::istreambuf_iterator<char>(file)), {});
    EXPECT_NE(report.find("SIGSEGV"), std::string::npos);
    std::filesystem::remove(path, ec);
}
#endif
