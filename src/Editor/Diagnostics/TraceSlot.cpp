#include "TraceSlot.hpp"

#include <chrono>
#include <exception>
#include <utility>

namespace diagnostics
{
    void TraceSlot::Load(const std::filesystem::path &path)
    {
        if(mResult.valid())
        {
            if(path == mLoadingPath)
            {
                mNextPath.reset();
            }
            else
            {
                mNextPath = path;
            }
            return;
        }
        mLoadingPath = path;
        mResult      = std::async(std::launch::async, [path] { return PerfettoTrace::Load(path); });
    }

    void TraceSlot::Poll()
    {
        if(!mResult.valid() ||
           mResult.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        {
            return;
        }
        ++mGeneration;
        mTrace.reset();
        mError.clear();
        mPath = mLoadingPath;
        try
        {
            if(auto result = mResult.get())
            {
                mTrace = std::make_shared<const PerfettoTrace>(std::move(*result));
            }
            else
            {
                mError = std::move(result.error());
            }
        }
        catch(const std::exception &exception)
        {
            mError = exception.what(); // Out of memory on a huge trace.
        }
        if(const auto next = std::exchange(mNextPath, std::nullopt))
        {
            Load(*next);
        }
    }
} // namespace diagnostics
