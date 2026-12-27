#include "render/background_task.hpp"

#include <utility>

namespace render
{
BackgroundTask::BackgroundTask() : thread([this] { run(); }) {}

BackgroundTask::~BackgroundTask()
{
	{
		const std::lock_guard lock(mutex);
		is_ending = true;
	}
	changed.notify_all();
	thread.join();
}

void BackgroundTask::start(std::function<void()> new_work)
{
	{
		const std::lock_guard lock(mutex);
		work = std::move(new_work);
		is_busy = true;
	}
	changed.notify_all();
}

bool BackgroundTask::wait_for(std::chrono::milliseconds time)
{
	std::unique_lock lock(mutex);
	return changed.wait_for(lock, time, [&] { return !is_busy; });
}

void BackgroundTask::wait()
{
	std::unique_lock lock(mutex);
	changed.wait(lock, [&] { return !is_busy; });
	if (error) std::rethrow_exception(std::exchange(error, nullptr));
}

void BackgroundTask::run()
{
	std::unique_lock lock(mutex);
	while (true)
	{
		changed.wait(lock, [&] { return is_busy || is_ending; });
		if (!is_busy) return;
		const std::function<void()> current = std::exchange(work, nullptr);
		lock.unlock();
		std::exception_ptr new_error;
		try
		{
			current();
		}
		catch (...)
		{
			new_error = std::current_exception();
		}
		lock.lock();
		error = new_error;
		is_busy = false;
		changed.notify_all();
	}
}
} // namespace render
