#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Events/Event.hpp"

namespace FRIGGA_NAMESPACE
{

    class FRI_API Layer
    {
      private:
        std::string mName;

      public:
        Layer(const std::string &name = "Layer");
        virtual ~Layer() = default;

        virtual void onAttach() {}
        virtual void onDettach() {}
        virtual void onSuspend() {}
        virtual void onGuiBegin() {}
        virtual void onGuiEnd()
        {
            onGui();
        }
        virtual void onGui() {}
        virtual void onEvent(Event &event) {}
        virtual void onUpdate() {}

        const std::string &getName() const
        {
            return mName;
        }
    };

} // namespace FRIGGA_NAMESPACE
