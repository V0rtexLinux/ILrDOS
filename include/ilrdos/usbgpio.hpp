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

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace ilrdos {

// Largura (µs) do primeiro pulso alto de `echoBit` em `samples`, começando em `from` (pula um nível alto que já estava
// ligado no início). Ignora pulso cortado no fim do buffer. Pura, testável sem hardware.
inline std::optional<double> extractPulseUs(const std::vector<std::uint8_t>& samples, unsigned echoBit, std::size_t from,
                                            double periodUs) {
    const std::uint8_t mask = static_cast<std::uint8_t>(1u << echoBit);
    std::size_t i = from;
    while (i < samples.size() && (samples[i] & mask)) ++i;           // eco já alto: espera descer
    while (i < samples.size() && !(samples[i] & mask)) ++i;          // sobe
    if (i >= samples.size()) return std::nullopt;
    const std::size_t rise = i;
    while (i < samples.size() && (samples[i] & mask)) ++i;           // desce
    if (i >= samples.size()) return std::nullopt;
    return static_cast<double>(i - rise) * periodUs;
}

class UsbGpioBackend {
public:
    virtual ~UsbGpioBackend() = default;
    virtual unsigned lines() const = 0;
    virtual bool setOutput(unsigned line, bool high) = 0;   // torna a linha saída e escreve
    virtual bool setInput(unsigned line) = 0;
    virtual std::optional<bool> get(unsigned line) = 0;
    // Dispara `trig` (10 µs) e mede o pulso alto de `echo` (HC-SR04) com tempo medido pela própria placa. µs ou nullopt.
    virtual std::optional<double> pulseWidthUs(unsigned trig, unsigned echo, unsigned timeoutUs) = 0;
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
        ftdi_set_latency_timer(ctx_, 1);
        if (ftdi_set_baudrate(ctx_, 62500) < 0 || ftdi_set_bitmode(ctx_, 0x00, BITMODE_BITBANG) < 0) {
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

    // Bit-bang assíncrono: cada byte escrito sai e amostra os pinos no mesmo tick (relógio da placa, não do USB).
    // O período do tick é calibrado medindo duas rajadas de tamanhos diferentes (o atraso fixo do USB se cancela).
    std::optional<double> pulseWidthUs(unsigned trig, unsigned echo, unsigned timeoutUs) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (trig > 7 || echo > 7 || trig == echo) return std::nullopt;
        dir_ |= static_cast<std::uint8_t>(1u << trig);
        dir_ &= static_cast<std::uint8_t>(~(1u << echo));
        val_ &= static_cast<std::uint8_t>(~(1u << trig));
        if (ftdi_set_bitmode(ctx_, dir_, BITMODE_BITBANG) < 0) return std::nullopt;
        if (periodUs_ <= 0.0 && !calibrate()) return std::nullopt;
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(timeoutUs / periodUs_) + 1, 40000);
        const std::size_t trigTicks = static_cast<std::size_t>(12.0 / periodUs_) + 1;
        std::vector<std::uint8_t> out(n, val_);
        for (std::size_t i = 0; i < trigTicks && i < n; ++i) out[i] = static_cast<std::uint8_t>(val_ | (1u << trig));
        std::vector<std::uint8_t> in;
        if (!burst(out, in) || in.size() < n) { apply(); return std::nullopt; }
        apply();
        return extractPulseUs(in, echo, trigTicks, periodUs_);
    }

private:
    bool burst(const std::vector<std::uint8_t>& out, std::vector<std::uint8_t>& in) {
        ftdi_tcioflush(ctx_);
        in.assign(out.size(), 0);
        if (ftdi_write_data(ctx_, out.data(), static_cast<int>(out.size())) != static_cast<int>(out.size())) return false;
        std::size_t got = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        while (got < out.size() && std::chrono::steady_clock::now() < deadline) {
            const int r = ftdi_read_data(ctx_, in.data() + got, static_cast<int>(out.size() - got));
            if (r < 0) return false;
            got += static_cast<std::size_t>(r);
        }
        in.resize(got);
        return got == out.size();
    }
    bool calibrate() {
        auto timeIt = [&](std::size_t n) -> double {
            std::vector<std::uint8_t> out(n, val_), in;
            const auto t0 = std::chrono::steady_clock::now();
            if (!burst(out, in)) return -1.0;
            return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        };
        const double a = timeIt(2000), b = timeIt(12000);
        if (a < 0 || b <= a) return false;
        periodUs_ = (b - a) / 10000.0;
        return periodUs_ > 0.05 && periodUs_ < 50.0;
    }
    double periodUs_{0.0};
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

    // Fluxo UIO: OUT(trig alto) · espera 12 µs · OUT(trig baixo) · N × (IN · espera 8 µs) — tudo executado dentro do CH341.
    // O período por amostra é calibrado com duas rajadas de tamanhos diferentes.
    std::optional<double> pulseWidthUs(unsigned trig, unsigned echo, unsigned timeoutUs) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (trig > 5 || echo > 7 || trig == echo) return std::nullopt;
        dir_ |= static_cast<std::uint8_t>(1u << trig);
        dir_ &= static_cast<std::uint8_t>(~(1u << echo));
        if (periodUs_ <= 0.0 && !calibrate()) return std::nullopt;
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(timeoutUs / periodUs_) + 1, 4000);
        std::vector<std::uint8_t> in;
        if (!stream(n, trig, true, in) || in.size() < n) return std::nullopt;
        return extractPulseUs(in, echo, 0, periodUs_);
    }

private:
    bool stream(std::size_t n, unsigned trig, bool pulse, std::vector<std::uint8_t>& in) {
        const unsigned char low = static_cast<unsigned char>(val_ & 0x3F & ~(1u << trig));
        std::vector<unsigned char> cmd{kUio, static_cast<unsigned char>(kStmDir | (dir_ & 0x3F))};
        if (pulse) {
            cmd.push_back(static_cast<unsigned char>(kStmOut | low | (1u << trig)));
            cmd.push_back(static_cast<unsigned char>(kStmUs | 12));
        }
        cmd.push_back(static_cast<unsigned char>(kStmOut | low));
        for (std::size_t i = 0; i < n; ++i) { cmd.push_back(kStmIn); cmd.push_back(static_cast<unsigned char>(kStmUs | 8)); }
        cmd.push_back(kStmEnd);
        int sent = 0;
        if (libusb_bulk_transfer(h_, 0x02, cmd.data(), static_cast<int>(cmd.size()), &sent, 1000) != 0) return false;
        in.assign(n, 0);
        std::size_t got = 0;
        while (got < n) {
            int r = 0;
            if (libusb_bulk_transfer(h_, 0x82, in.data() + got, static_cast<int>(n - got), &r, 1000) != 0 || r <= 0) break;
            got += static_cast<std::size_t>(r);
        }
        in.resize(got);
        return got == n;
    }
    bool calibrate() {
        auto timeIt = [&](std::size_t n) -> double {
            std::vector<std::uint8_t> in;
            const auto t0 = std::chrono::steady_clock::now();
            if (!stream(n, 0, false, in)) return -1.0;
            return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        };
        const double a = timeIt(200), b = timeIt(1200);
        if (a < 0 || b <= a) return false;
        periodUs_ = (b - a) / 1000.0;
        return periodUs_ > 1.0 && periodUs_ < 500.0;
    }
    double periodUs_{0.0};
    static constexpr unsigned char kStmUs = 0xC0;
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
