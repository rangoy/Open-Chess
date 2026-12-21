#ifndef WIFI_POWER_H
#define WIFI_POWER_H

// WiFi transmit power, shared by every place that (re)connects.
//
// Starts at 15 dBm, a bit below full power (about 20 dBm), to soften the
// current spikes on a weak supply. After the first lost connection it goes
// to full power and stays there until reboot: a drop means the link is
// marginal (antenna shielded, far from the router), and switching back
// down would only invite the next drop.

#include <WiFi.h>

inline wifi_power_t& wifiTxPowerLevel() {
    static wifi_power_t level = WIFI_POWER_15dBm;
    return level;
}

// Applies the current level. Call it after WiFi.begin(), which can reset it.
inline void applyWiFiTxPower() {
    WiFi.setTxPower(wifiTxPowerLevel());
}

// Called when a connection drop is noticed. Returns true if the power was
// raised.
inline bool raiseWiFiTxPowerAfterDrop() {
    if (wifiTxPowerLevel() == WIFI_POWER_19_5dBm) return false;
    wifiTxPowerLevel() = WIFI_POWER_19_5dBm;
    applyWiFiTxPower();
    return true;
}

#endif
