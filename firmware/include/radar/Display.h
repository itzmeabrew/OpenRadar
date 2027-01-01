#pragma once
#include "Color.h"
#include <cstdint>

namespace radar
{
    // OpenRadar drawing interfaces. The device firmware connects these to
    // the external HUB75 driver library.
    struct Canvas
    {
        // A virtual destructor allows safe deletion through a Canvas pointer.
        virtual ~Canvas() = default;
        // '= 0' declares pure virtual methods. A concrete subclass implements them.
        virtual std::uint16_t width() const = 0;
        virtual std::uint16_t height() const = 0;
        virtual void pixel(int x, int y, std::uint16_t rgb565) = 0;

        // Buffered canvases can clear their pixels in one bulk operation.
        virtual void clearPixels()
        {
            const int columns = width(), rows = height();
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < columns; ++x)
                    pixel(x, y, 0);
        }

        // Old Canvas subclasses continue to work through this RGB565 adapter.
        virtual void pixelRgb(int x, int y, Rgb888 color)
        {
            pixel(x, y, toRgb565(color));
        }
    };

    // Display inherits the Canvas interface and adds display-specific methods.
    struct Display : Canvas
    {
        virtual void setBrightness(std::uint8_t level) = 0;
        virtual void present() = 0;
        // The default keeps old Display subclasses source-compatible.
        virtual bool setColorCalibration(const ColorCalibration &) { return false; }
    };

    // Small, portable guard for the ESP32 display's blank-init-clear-release order.
    class DisplayStartupGate final
    {
    public:
        void beginBlank()
        {
            blank_ = true;
            driverReady_ = false;
            driverFailed_ = false;
            buffersCleared_ = 0;
            released_ = false;
        }

        // A failed driver init leaves the gate blank and permanently closed for this boot.
        void driverInitialized(bool success)
        {
            if (!success)
            {
                driverReady_ = false;
                driverFailed_ = true;
                return;
            }
            driverReady_ = blank_ && !driverFailed_;
        }

        void bufferCleared()
        {
            if (driverReady_ && buffersCleared_ < 2)
                ++buffersCleared_;
        }

        bool canReleaseBuffer() const
        {
            return blank_ && driverReady_ && buffersCleared_ == 2 && !released_;
        }

        bool releaseBuffer()
        {
            if (!canReleaseBuffer())
                return false;
            released_ = true;
            return true;
        }

        bool staysBlank() const { return !released_; }

    private:
        bool blank_ = false;
        bool driverReady_ = false;
        bool driverFailed_ = false;
        std::uint8_t buffersCleared_ = 0;
        bool released_ = false;
    };

} // namespace radar
