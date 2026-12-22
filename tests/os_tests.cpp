// Phase 2 tests: task queue, background worker, line reader, signal pipe.

#include "os/SignalPipe.h"
#include "os/TaskQueue.h"
#include "os/Worker.h"
#include "ui/LineReader.h"

#include "TestHarness.h"

#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <stdexcept>
#include <thread>

using namespace cvault;
using namespace std::chrono_literals;

namespace {

template <typename Predicate>
bool waitUntil(Predicate done, std::chrono::milliseconds timeout = 5000ms) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

bool allFinished(const os::Worker& worker) {
    for (const auto& job : worker.jobs()) {
        if (job.state == os::JobState::Queued || job.state == os::JobState::Running) {
            return false;
        }
    }
    return true;
}

struct Pipe {
    int fds[2] = {-1, -1};
    Pipe() { CHECK(::pipe(fds) == 0); }
    ~Pipe() {
        closeWrite();
        if (fds[0] >= 0) ::close(fds[0]);
    }
    int readEnd() const { return fds[0]; }
    void write(const std::string& text) {
        CHECK(::write(fds[1], text.data(), text.size()) == static_cast<ssize_t>(text.size()));
    }
    void closeWrite() {
        if (fds[1] >= 0) {
            ::close(fds[1]);
            fds[1] = -1;
        }
    }
};

void testQueueFifoAndCloseDrains() {
    os::TaskQueue<int> queue;
    CHECK(queue.push(1));
    CHECK(queue.push(2));
    CHECK(queue.push(3));
    queue.close();
    CHECK(!queue.push(4)); // closed: rejected
    CHECK(queue.pop() == 1);
    CHECK(queue.pop() == 2);
    CHECK(queue.pop() == 3); // items queued before close() still drain
    CHECK(!queue.pop().has_value());
}

void testQueueCloseWakesBlockedConsumer() {
    os::TaskQueue<int> queue;
    std::atomic<bool> returned{false};
    std::thread consumer([&] {
        CHECK(!queue.pop().has_value());
        returned = true;
    });
    std::this_thread::sleep_for(50ms);
    CHECK(!returned); // sleeping on the condition variable, not spinning out
    queue.close();
    consumer.join();
    CHECK(returned);
}

void testQueueManyProducersAndConsumers() {
    constexpr int producers = 4;
    constexpr int consumers = 3;
    constexpr int perProducer = 2000;
    os::TaskQueue<int> queue;
    std::atomic<long long> sum{0};
    std::atomic<int> count{0};

    std::vector<std::thread> threads;
    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&] {
            while (auto item = queue.pop()) {
                sum += *item;
                ++count;
            }
        });
    }
    std::vector<std::thread> producerThreads;
    for (int p = 0; p < producers; ++p) {
        producerThreads.emplace_back([&] {
            for (int i = 1; i <= perProducer; ++i) {
                queue.push(i);
            }
        });
    }
    for (auto& t : producerThreads) t.join();
    queue.close();
    for (auto& t : threads) t.join();

    CHECK(count == producers * perProducer); // nothing lost or duplicated
    CHECK(sum == static_cast<long long>(producers) * perProducer * (perProducer + 1) / 2);
}

void testWorkerRunsJobsInOrderWithProgress() {
    os::Worker worker;
    std::vector<int> order; // written only by the worker thread, read after join
    const auto first = worker.submit("first", [&](os::JobContext& ctx) {
        order.push_back(1);
        ctx.setProgress(10, 10);
        return std::string("one");
    });
    const auto second = worker.submit("second", [&](os::JobContext&) {
        order.push_back(2);
        return std::string("two");
    });
    CHECK(first && second && *second == *first + 1);
    CHECK(waitUntil([&] { return allFinished(worker); }));

    const auto jobs = worker.jobs();
    CHECK(jobs.size() == 2);
    CHECK(jobs[0].state == os::JobState::Succeeded && jobs[0].message == "one");
    CHECK(jobs[0].done == 10 && jobs[0].total == 10);
    CHECK(jobs[1].state == os::JobState::Succeeded && jobs[1].message == "two");

    CHECK(worker.takeFinished().size() == 2);
    CHECK(worker.takeFinished().empty()); // each job is announced once
    worker.stop();
    CHECK((order == std::vector<int>{1, 2}));
}

void testWorkerReportsFailure() {
    os::Worker worker;
    worker.submit("broken", [](os::JobContext&) -> std::string {
        throw std::runtime_error("disk full");
    });
    CHECK(waitUntil([&] { return allFinished(worker); }));
    const auto jobs = worker.jobs();
    CHECK(jobs.size() == 1);
    CHECK(jobs[0].state == os::JobState::Failed && jobs[0].message == "disk full");
}

void testWorkerStopCancelsRunningAndQueued() {
    os::Worker worker;
    std::atomic<bool> started{false};
    worker.submit("endless", [&](os::JobContext& ctx) -> std::string {
        started = true;
        for (;;) {
            ctx.checkpoint();
            std::this_thread::sleep_for(10ms);
        }
    });
    std::atomic<bool> secondRan{false};
    worker.submit("never runs", [&](os::JobContext&) {
        secondRan = true;
        return std::string();
    });
    CHECK(waitUntil([&] { return started.load(); }));

    const auto begin = std::chrono::steady_clock::now();
    worker.stop();
    CHECK(std::chrono::steady_clock::now() - begin < 2s); // prompt, not a hang

    const auto jobs = worker.jobs();
    CHECK(jobs[0].state == os::JobState::Cancelled);
    CHECK(jobs[1].state == os::JobState::Cancelled);
    CHECK(!secondRan);
    CHECK(!worker.submit("late", [](os::JobContext&) { return std::string(); }).has_value());
    worker.stop(); // idempotent
}

void testWorkerSnapshotsWhileJobUpdates() {
    // Run under the tsan preset: the UI reads job state while the worker writes it.
    os::Worker worker;
    worker.submit("busy", [](os::JobContext& ctx) {
        for (std::uint64_t i = 1; i <= 2000; ++i) {
            ctx.setProgress(i, 2000);
        }
        return std::string("ok");
    });
    std::uint64_t lastSeen = 0;
    bool monotonic = true;
    while (!allFinished(worker)) {
        const auto jobs = worker.jobs();
        if (jobs[0].done < lastSeen) monotonic = false;
        lastSeen = jobs[0].done;
    }
    CHECK(monotonic);
    CHECK(worker.jobs()[0].done == 2000);
}

void testLineReaderSplitsAndJoinsChunks() {
    Pipe input;
    ui::LineReader reader(input.readEnd(), -1);
    input.write("one\ntwo\r\nthr"); // two lines and a partial one in a single read
    using S = ui::LineReader::Status;
    auto r = reader.readLine();
    CHECK(r.status == S::Line && r.line == "one");
    r = reader.readLine();
    CHECK(r.status == S::Line && r.line == "two"); // CRLF stripped
    input.write("ee\ntail");
    input.closeWrite();
    r = reader.readLine();
    CHECK(r.status == S::Line && r.line == "three");
    r = reader.readLine();
    CHECK(r.status == S::Line && r.line == "tail"); // last line without newline
    CHECK(reader.readLine().status == S::EndOfInput);
}

void testLineReaderWakesOnInterrupt() {
    Pipe input; // writer stays open: a plain read() would block forever
    Pipe interrupt;
    ui::LineReader reader(input.readEnd(), interrupt.readEnd());
    std::thread waker([&] {
        std::this_thread::sleep_for(50ms);
        interrupt.write("x");
    });
    CHECK(reader.readLine().status == ui::LineReader::Status::Interrupted);
    waker.join();
    // Sticky: the byte is not consumed, so later prompts also stop.
    CHECK(reader.readLine().status == ui::LineReader::Status::Interrupted);
}

// Must run last: a delivered signal stays "requested" for the whole process.
void testSignalPipeSetsFlagAndWakesReader() {
    os::SignalPipe::install();
    os::SignalPipe::install(); // idempotent
    CHECK(!os::SignalPipe::requested());

    CHECK(std::raise(SIGTERM) == 0); // handler runs instead of killing the process
    CHECK(os::SignalPipe::requested());
    CHECK(os::SignalPipe::lastSignal() == SIGTERM);

    pollfd fd{os::SignalPipe::fd(), POLLIN, 0};
    CHECK(::poll(&fd, 1, 0) == 1);

    Pipe input;
    ui::LineReader reader(input.readEnd(), os::SignalPipe::fd());
    CHECK(reader.readLine().status == ui::LineReader::Status::Interrupted);
}

} // namespace

int main() {
    return test::run({
        {"queue is FIFO and drains after close", testQueueFifoAndCloseDrains},
        {"queue close wakes a blocked consumer", testQueueCloseWakesBlockedConsumer},
        {"queue with many producers and consumers", testQueueManyProducersAndConsumers},
        {"worker runs jobs in order with progress", testWorkerRunsJobsInOrderWithProgress},
        {"worker reports a failing job", testWorkerReportsFailure},
        {"worker stop cancels running and queued jobs", testWorkerStopCancelsRunningAndQueued},
        {"worker snapshots while a job updates", testWorkerSnapshotsWhileJobUpdates},
        {"line reader splits and joins chunks", testLineReaderSplitsAndJoinsChunks},
        {"line reader wakes on interrupt", testLineReaderWakesOnInterrupt},
        {"signal pipe sets flag and wakes reader", testSignalPipeSetsFlagAndWakesReader},
    });
}
