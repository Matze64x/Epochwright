#pragma once

#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>

namespace render
{
// A thread that does one thing at a time, while whoever has started it can do something else.
class BackgroundTask
{
public:
	BackgroundTask();
	// waits until it is done
	~BackgroundTask();
	BackgroundTask(const BackgroundTask&) = delete;
	BackgroundTask& operator=(const BackgroundTask&) = delete;

	// only when nothing is being done
	void start(std::function<void()> new_work);
	// returns false if it still isn't done after that time
	bool wait_for(std::chrono::milliseconds time);
	// also throws what was thrown by the work, once
	void wait();

private:
	std::mutex mutex;
	std::condition_variable changed;
	std::function<void()> work;
	std::exception_ptr error;
	bool is_busy = false;
	bool is_ending = false;
	// after what it uses
	std::thread thread;

	void run();
};
} // namespace render
