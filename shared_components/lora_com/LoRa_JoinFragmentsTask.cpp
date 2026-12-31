#include "esp_log.h"
#include "LoRa_Communication.hpp"
#include "mutex_helper.hpp"
#include "freertos/task.h"
#include <ranges>

void LoRa_CommunicationClass::joinFragmentsEntry(void* param) {
    getInstancePtr()->joinFragmentsLoop();
}

void LoRa_CommunicationClass::joinFragmentsLoop() {
    while (true) {
        WITH_MUTEX(receivedFragmentsMutex) {
            const TickType_t now = xTaskGetTickCount();
            std::vector<uint64_t> fragmentsToRemove;
            for (auto& [key, fragments_cache] : receivedFragments) {
                if (fragments_cache.header.totalFragments == fragments_cache.fragments.size()) {
                    try {
                        auto data = joinData(fragments_cache);
                        WITH_MUTEX(receivedPacketsMutex) {
                            receivedPackets.emplace_back(std::move(data));
                        }
                        fragmentsToRemove.emplace_back(key);
                    }catch (std::exception& e) {
                        ESP_LOGE("LoRaJoinFragments", "%s", e.what());
                    }
                }
                else if (pdTICKS_TO_MS(now - fragments_cache.lastUpdate) > fragmentCacheTimeoutMs) {
                    // the sender gave up; keeping the entry would leak memory and block the messageId when it wraps
                    const auto& h = fragments_cache.header;
                    ESP_LOGW("LoRaJoinFragments",
                             "Evicting incomplete message msgId=%u from %02x%02x%02x%02x (%zu/%u fragments)",
                             h.messageId, h.senderId[0], h.senderId[1], h.senderId[2], h.senderId[3],
                             fragments_cache.fragments.size(), h.totalFragments);
                    fragmentsToRemove.emplace_back(key);
                }
            }
            for (const auto key : fragmentsToRemove) {
                receivedFragments.erase(key);
            }
        }

        vTaskDelay(LORA_RX_POLL_DELAY);
    }
}
