#pragma once
#include <cstdint>
#include <cstddef>
#include <functional>
#include <queue>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace MyEngine::Grafika {
class KepkockaGraf {
public:
    using Eroforras = std::size_t;
    using Menet = std::size_t;
    enum class Allapot : std::uint8_t {
        Kozos,
        RenderCel,
        MelysegIras,
        PixelShaderOlvasas,
        ComputeShaderOlvasas,
        NemRaszterIras,
        MasolasiForras,
        MasolasiCel,
        Megjelenites
    };
    enum class Hozzaferes { Olvas, Iras, OlvasIras };
    struct Hasznalat { Eroforras eroforras; Hozzaferes hozzaferes; Allapot allapot; };
    using Atmenet = std::function<void(Allapot)>;
    using Vegrehajtas = std::function<void()>;
    using Megfigyelo = std::function<void(const std::string&, bool)>;

    Eroforras Importal(std::string nev, Atmenet atmenet) {
        return EroforrasHozzaad(std::move(nev), std::move(atmenet), true);
    }
    Eroforras Nyilvantart(std::string nev, Atmenet atmenet) {
        return EroforrasHozzaad(std::move(nev), std::move(atmenet), false);
    }
    Menet MenetetHozzaad(std::string nev, std::vector<Hasznalat> hasznalatok, Vegrehajtas vegrehajtas) {
        if (!vegrehajtas) throw std::invalid_argument("Render graph pass has no executor");
        for (std::size_t i = 0; i < hasznalatok.size(); ++i) {
            if (hasznalatok[i].eroforras >= eroforrasok_.size()) throw std::out_of_range("Render graph resource");
            for (std::size_t j = 0; j < i; ++j) {
                if (hasznalatok[i].eroforras == hasznalatok[j].eroforras)
                    throw std::invalid_argument("Declare one combined access per pass/resource");
            }
        }
        menetek_.push_back({std::move(nev), std::move(hasznalatok), std::move(vegrehajtas), {}});
        return menetek_.size() - 1;
    }
    void Utan(Menet menet, Menet elozo) {
        if (menet >= menetek_.size() || elozo >= menetek_.size() || menet == elozo)
            throw std::invalid_argument("Invalid render graph dependency");
        menetek_[menet].utana.push_back(elozo);
    }
    std::vector<Menet> Fordit() const {
        const auto n = menetek_.size(), ervenytelen = n;
        std::vector<std::vector<Menet>> kovetkezok(n);
        std::vector<std::size_t> bejovo(n, 0);
        struct Utkozes { Menet iro; std::vector<Menet> olvasok; bool inicializalt; };
        std::vector<Utkozes> utkozesek;
        utkozesek.reserve(eroforrasok_.size());
        for (const auto& eroforras : eroforrasok_) utkozesek.push_back({ervenytelen, {}, eroforras.importalt});
        auto el = [&](Menet from, Menet to) {
            if (from == ervenytelen || from == to) return;
            kovetkezok[from].push_back(to);
            ++bejovo[to];
        };
        for (Menet m = 0; m < n; ++m) {
            for (auto e : menetek_[m].utana) el(e, m);
            for (const auto& h : menetek_[m].hasznalatok) {
                auto& utkozes = utkozesek[h.eroforras];
                if (h.hozzaferes != Hozzaferes::Iras && !utkozes.inicializalt)
                    throw std::logic_error("Read before first write: " + eroforrasok_[h.eroforras].nev);
                el(utkozes.iro, m);
                if (h.hozzaferes == Hozzaferes::Olvas) utkozes.olvasok.push_back(m);
                else {
                    for (auto olvaso : utkozes.olvasok) el(olvaso, m);
                    utkozes.olvasok.clear();
                    utkozes.iro = m;
                    utkozes.inicializalt = true;
                }
            }
        }
        std::priority_queue<Menet, std::vector<Menet>, std::greater<Menet>> kesz;
        for (Menet m = 0; m < n; ++m) if (!bejovo[m]) kesz.push(m);
        std::vector<Menet> sorrend;
        sorrend.reserve(n);
        while (!kesz.empty()) {
            const auto m = kesz.top();
            kesz.pop();
            sorrend.push_back(m);
            for (auto kovetkezo : kovetkezok[m]) if (--bejovo[kovetkezo] == 0) kesz.push(kovetkezo);
        }
        if (sorrend.size() != n) throw std::logic_error("Render graph dependency cycle");
        return sorrend;
    }
    void Futtat(const Megfigyelo& megfigyelo = {}) const {
        const auto sorrend = Fordit();
        for (const auto m : sorrend) {
            const auto& menet = menetek_[m];
            if (megfigyelo) megfigyelo(menet.nev, true);
            for (const auto& h : menet.hasznalatok) {
                if (eroforrasok_[h.eroforras].atmenet) eroforrasok_[h.eroforras].atmenet(h.allapot);
            }
            menet.vegrehajtas();
            if (megfigyelo) megfigyelo(menet.nev, false);
        }
    }

private:
    struct EroforrasAdat { std::string nev; Atmenet atmenet; bool importalt; };
    struct MenetAdat { std::string nev; std::vector<Hasznalat> hasznalatok; Vegrehajtas vegrehajtas; std::vector<Menet> utana; };
    Eroforras EroforrasHozzaad(std::string nev, Atmenet atmenet, bool importalt) {
        eroforrasok_.push_back({std::move(nev), std::move(atmenet), importalt});
        return eroforrasok_.size() - 1;
    }
    std::vector<EroforrasAdat> eroforrasok_;
    std::vector<MenetAdat> menetek_;
};
}
