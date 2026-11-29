// ILrDOS — GPIO por placas USB sem driver de GPIO no kernel: FT232H (libftdi1) e CH341A (libusb).
// Uso: --gpio-chip ft232h  |  --gpio-chip ch341   (ou GPIO_CHIP=... em ilrdos-robot.txt).
//  * FT232H: linhas 0-7 = ADBUS0-7 (bit-bang assíncrono). Reivindica o dispositivo (some o /dev/ttyUSB dele).
//  * CH341A (1a86:5512): linhas 0-5 = D0-D5 (entrada/saída), 6-7 = D6/D7 (só entrada).
//  * Latência de USB (~1 ms): serve para olho, alerta, ponte H e sensores lentos; NÃO serve para sonar (eventos de borda)
//    nem PWM rápido. Níveis de 3,3 V (FT232H) / 5 V ou 3,3 V conforme a placa (CH341): confira antes de ligar.
#pragma once

#ifdef ILRDOS_HAVE_USBGPIO
#include <ftdi.h>
#include <libusb.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>

namespace ilrdos {

class UsbGpioBackend {
public:
    virtual ~UsbGpioBackend() = default;
    virtual unsigned lines() const = 0;
    virtual bool setOutput(unsigned line, bool high) = 0;   // torna a linha saída e escreve
    virtual bool setInput(unsigned line) = 0;
    virtual std::optional<bool> get(unsigned line) = 0;
};

class Ft232hGpio : public UsbGpioBackend {
public:
    Ft232hGpio() {
        ctx_ = ftdi_new();
        if (!ctx_) throw std::runtime_error("FT232H: sem memória");
        if (ftdi_usb_open(ctx_, 0x0403, 0x6014) < 0) {   // libftdi desvincula o ftdi_sio sozinho
            const std::string why = ftdi_get_error_string(ctx_);
            ftdi_free(ctx_);
            throw std::runtime_error("FT232H (0403:6014) não encontrado/aberto: " + why);
        }
        ftdi_set_bitmode(ctx_, 0x00, BITMODE_RESET);
        if (ftdi_set_bitmode(ctx_, 0x00, BITMODE_BITBANG) < 0) {
            const std::string why = ftdi_get_error_string(ctx_);
            ftdi_usb_close(ctx_); ftdi_free(ctx_);
            throw std::runtime_error("FT232H: bit-bang falhou: " + why);
        }
    }
    ~Ft232hGpio() override {
        if (ctx_) { ftdi_set_bitmode(ctx_, 0x00, BITMODE_RESET); ftdi_usb_close(ctx_); ftdi_free(ctx_); }
    }
    unsigned lines() const override { return 8; }
    bool setOutput(unsigned line, bool high) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (line > 7) return false;
        dir_ |= static_cast<std::uint8_t>(1u << line);
        if (high) val_ |= static_cast<std::uint8_t>(1u << line); else val_ &= static_cast<std::uint8_t>(~(1u << line));
        return apply();
    }
    bool setInput(unsigned line) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (line > 7) return false;
        dir_ &= static_cast<std::uint8_t>(~(1u << line));
        return apply();
    }
    std::optional<bool> get(unsigned line) override {
        std::lock_guard<std::mutex> lock(mu_);
        std::uint8_t pins = 0;
        if (line > 7 || ftdi_read_pins(ctx_, &pins) < 0) return std::nullopt;
        return (pins >> line) & 1u;
    }

private:
    bool apply() {   // direção e valor entram juntos no modo bit-bang
        return ftdi_set_bitmode(ctx_, dir_, BITMODE_BITBANG) >= 0 && ftdi_write_data(ctx_, &val_, 1) == 1;
    }
    ftdi_context* ctx_{nullptr};
    std::mutex mu_;
    std::uint8_t dir_{0}, val_{0};
};

class Ch341Gpio : public UsbGpioBackend {
public:
    Ch341Gpio() {
        if (libusb_init(&ctx_) != 0) throw std::runtime_error("CH341: libusb_init falhou");
        h_ = libusb_open_device_with_vid_pid(ctx_, 0x1a86, 0x5512);
        if (!h_) { libusb_exit(ctx_); throw std::runtime_error("CH341A (1a86:5512) não encontrado. CH340/7523 é só serial."); }
        libusb_set_auto_detach_kernel_driver(h_, 1);
        if (libusb_claim_interface(h_, 0) != 0) {
            libusb_close(h_); libusb_exit(ctx_);
            throw std::runtime_error("CH341: não consegui reivindicar a interface USB (permissão/driver?)");
        }
        if (!push()) { libusb_release_interface(h_, 0); libusb_close(h_); libusb_exit(ctx_);
                       throw std::runtime_error("CH341: falha ao configurar as linhas"); }
    }
    ~Ch341Gpio() override {
        dir_ = 0; val_ = 0x00; push();   // tudo em alta impedância ao sair
        libusb_release_interface(h_, 0); libusb_close(h_); libusb_exit(ctx_);
    }
    unsigned lines() const override { return 8; }
    bool setOutput(unsigned line, bool high) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (line > 5) return false;   // D6/D7 são só entrada no CH341A
        dir_ |= static_cast<std::uint8_t>(1u << line);
        if (high) val_ |= static_cast<std::uint8_t>(1u << line); else val_ &= static_cast<std::uint8_t>(~(1u << line));
        return push();
    }
    bool setInput(unsigned line) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (line > 7) return false;
        dir_ &= static_cast<std::uint8_t>(~(1u << line));
        return line > 5 ? true : push();
    }
    std::optional<bool> get(unsigned line) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (line > 7) return std::nullopt;
        const unsigned char cmd[] = {kUio, kStmIn, kStmEnd};
        unsigned char in = 0;
        int n = 0;
        if (libusb_bulk_transfer(h_, 0x02, const_cast<unsigned char*>(cmd), sizeof(cmd), &n, 500) != 0) return std::nullopt;
        if (libusb_bulk_transfer(h_, 0x82, &in, 1, &n, 500) != 0 || n != 1) return std::nullopt;
        return (in >> line) & 1u;
    }

private:
    static constexpr unsigned char kUio = 0xAB, kStmIn = 0x00, kStmDir = 0x40, kStmOut = 0x80, kStmEnd = 0x20;
    bool push() {   // stream UIO: saída (6 bits) + direção (6 bits)
        unsigned char cmd[] = {kUio, static_cast<unsigned char>(kStmOut | (val_ & 0x3F)),
                               static_cast<unsigned char>(kStmDir | (dir_ & 0x3F)), kStmEnd};
        int n = 0;
        return libusb_bulk_transfer(h_, 0x02, cmd, sizeof(cmd), &n, 500) == 0 && n == static_cast<int>(sizeof(cmd));
    }
    libusb_context* ctx_{nullptr};
    libusb_device_handle* h_{nullptr};
    std::mutex mu_;
    std::uint8_t dir_{0}, val_{0};
};

// Backend ativo (um por processo). openGpioChip("ft232h"|"ch341") o cria.
inline std::shared_ptr<UsbGpioBackend>& usbGpioBackend() {
    static std::shared_ptr<UsbGpioBackend> backend;
    return backend;
}

}  // namespace ilrdos
#endif  // ILRDOS_HAVE_USBGPIO
