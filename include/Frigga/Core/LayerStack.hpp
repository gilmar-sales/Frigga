#pragma once

#include <Frigga/Export.hpp>

#include "Layer.hpp"

namespace FRIGGA_NAMESPACE
{

    class FRI_API LayerStack
    {
      private:
        std::vector<skr::Arc<Layer>> m_layers;
        unsigned m_lastIndex;

      public:
        LayerStack(): m_lastIndex(0) {};
        ~LayerStack();

        void pushLayer(skr::Arc<Layer> layer);
        void pushOverlay(skr::Arc<Layer> layer);
        void popLayer(skr::Arc<Layer> layer);
        void popOverlay(skr::Arc<Layer> layer);

        auto begin()
        {
            return m_layers.begin();
        }

        auto end()
        {
            return m_layers.end();
        }

        auto rbegin()
        {
            return m_layers.rbegin();
        }

        auto rend()
        {
            return m_layers.rend();
        }

        auto begin() const
        {
            return m_layers.begin();
        }

        auto end() const
        {
            return m_layers.end();
        }

        auto rbegin() const
        {
            return m_layers.rbegin();
        }

        auto rend() const
        {
            return m_layers.rend();
        }
    };

} // namespace FRIGGA_NAMESPACE
