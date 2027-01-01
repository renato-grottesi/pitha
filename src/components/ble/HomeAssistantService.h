#pragma once

#include <array>
#include <cstdint>
#define min // workaround: nimble's min/max macros conflict with libstdc++
#define max
#include <host/ble_gap.h>
#include <host/ble_uuid.h>
#undef max
#undef min

namespace Pinetime {
  namespace Controllers {
    class NimbleController;
    class SimpleWeatherService;
    class Settings;

    class HomeAssistantService {
    public:
      static constexpr uint8_t NumLights = 6;
      static constexpr uint8_t NumSwitches = 6;
      static constexpr uint8_t NumTemps = 6;

      enum class CommandType : uint8_t {
        None = 0x00,
        Light = 0x01,
        Switch = 0x02,
        Thermostat = 0x03,
        RefreshRequest = 0x04,
        TvRemote = 0x05,
        AutoAway = 0x06,
        FalseAlarm = 0x07,
        LightPreset = 0x08,
        LucidEvent = 0x09,
      };

      enum class LucidEvent : uint8_t {
        NightRemCue = 1,
        PreAlarmRemDone = 2,
        AwakeConfirmed = 3,
      };

      enum class AutoAwayStatus : uint8_t {
        ArmedHome = 0,
        Paused = 1,
        AwayActive = 2,
      };

      enum class TvButton : uint8_t {
        VolUp = 0,
        ArrowUp = 1,
        Power = 2,
        ArrowLeft = 3,
        Select = 4,
        ArrowRight = 5,
        VolDown = 6,
        ArrowDown = 7,
        Back = 8,
        Mute = 9,
        Home = 10,
        MovieScene = 11,
      };

      struct LightState {
        char name[9];
        uint8_t brightness;
        uint8_t savedBrightness;
        uint8_t colorTemp; // 0 = Warmest, 100 = Coolest
      };

      struct SwitchItem {
        char name[9];
        bool state;
      };

      struct TempSensor {
        int16_t tempX10; // in 0.1 C units (e.g. 215 = 21.5 C)
        char name[9];
        bool valid;
      };

      using LucidCueAckCallback = void (*)(void* ctx);

      explicit HomeAssistantService(NimbleController& nimble);

      void Init();
      void SetWeatherService(SimpleWeatherService* weatherService) {
        this->weatherService = weatherService;
      }
      void SetLucidCueAckCallback(LucidCueAckCallback cb, void* ctx) {
        this->lucidCueAckCb = cb;
        this->lucidCueAckCtx = ctx;
      }
      void SetSettings(Settings* settings);
      int OnAccess(struct ble_gatt_access_ctxt* ctxt);
      void OnSubscribe(uint16_t attrHandle, bool subscribed);

      void SetLight(uint8_t index, uint8_t brightness, uint8_t colorTemp, bool notifyBle = true);
      void SendLightPreset(uint8_t index, bool isScene);
      const LightState& GetLight(uint8_t index) const {
        return lights[index % NumLights];
      }

      void SetSwitch(uint8_t index, bool state, bool notifyBle = true);
      bool ToggleSwitch(uint8_t index);
      const SwitchItem& GetSwitch(uint8_t index) const {
        return switches[index % NumSwitches];
      }

      void SetThermostatTarget(uint8_t targetC, bool notifyBle = true);
      uint8_t GetThermostatTarget() const {
        return thermostatTargetC;
      }
      int16_t GetThermostatCurrentX10() const {
        return thermostatCurrentX10;
      }
      bool HasThermostatCurrent() const {
        return thermostatHasCurrent;
      }

      const TempSensor& GetTempSensor(uint8_t index) const {
        return tempSensors[index % NumTemps];
      }

      static bool IsSlotHidden(const char* name) {
        if (name == nullptr || name[0] == '\0') {
          return true;
        }
        return (name[0] == 'N' || name[0] == 'n') && (name[1] == 'O' || name[1] == 'o') && (name[2] == 'N' || name[2] == 'n') &&
               (name[3] == 'E' || name[3] == 'e') && name[4] == '\0';
      }

      void NotifyScreenOpen(uint8_t screenId);
      void SendTvCommand(TvButton button);
      void SendFalseAlarm();
      void SendLucidEvent(LucidEvent event);
      void RestartBluetooth();
      bool IsBleConnected() const;

      void SetAutoAwayEnabled(bool enabled, bool notifyBle = true);
      bool GetAutoAwayEnabled() const {
        return autoAwayEnabled;
      }
      AutoAwayStatus GetAutoAwayStatus() const {
        return autoAwayStatus;
      }
      bool IsAutoAwayPendingSync() const {
        return autoAwayPendingSync;
      }
      uint32_t GetAutoAwayVersion() const {
        return autoAwayVersion;
      }

      uint32_t GetStateVersion() const {
        return stateVersion;
      }
      uint32_t GetLightsVersion() const {
        return lightsVersion;
      }
      uint32_t GetSwitchesVersion() const {
        return switchesVersion;
      }
      uint32_t GetThermostatVersion() const {
        return thermostatVersion;
      }
      uint32_t GetTempsVersion() const {
        return tempsVersion;
      }

      bool HasSolarSync() const {
        return hasSolarSync;
      }
      int16_t GetSolarLatX10() const {
        return solarLatX10;
      }
      int16_t GetSolarOffsetMin() const {
        return solarOffsetMin;
      }
      uint32_t GetSolarVersion() const {
        return solarVersion;
      }

      const uint8_t* GetMfgAdvData() const {
        return mfgAdvData.data();
      }
      uint8_t GetMfgAdvDataLen() const {
        return static_cast<uint8_t>(mfgAdvData.size());
      }

    private:
      void SendCommand(CommandType type, uint8_t arg1, uint8_t arg2, uint8_t arg3);
      void ParseWritePayload(const uint8_t* data, uint16_t len);

      NimbleController& nimble;
      SimpleWeatherService* weatherService = nullptr;
      Settings* settings = nullptr;
      LucidCueAckCallback lucidCueAckCb = nullptr;
      void* lucidCueAckCtx = nullptr;

      struct ble_gatt_chr_def characteristicDefinition[3];
      struct ble_gatt_svc_def serviceDefinition[2];
      uint16_t cmdCharHandle {};
      uint16_t stateCharHandle {};

      std::array<LightState, NumLights> lights {{
        {"Kitchen", 80, 80, 40},
        {"Living", 80, 80, 30},
        {"Outside", 100, 100, 60},
        {"Bedroom", 50, 50, 20},
        {"Office", 90, 90, 65},
        {"All", 80, 80, 40},
      }};

      std::array<SwitchItem, NumSwitches> switches {{
        {"Heater", false},
        {"Office", false},
        {"Fridge", true},
        {"Alarm", false},
        {"AtHome", true},
        {"Extra", false},
      }};

      uint8_t thermostatTargetC = 19;
      int16_t thermostatCurrentX10 = 200;
      bool thermostatHasCurrent = false;

      std::array<TempSensor, NumTemps> tempSensors {{
        {0, "Kitchen", false},
        {0, "Living", false},
        {0, "Bedroom", false},
        {0, "Office", false},
        {0, "Outside", false},
        {0, "Extra", false},
      }};

      uint16_t cmdSeq = 0;
      std::array<uint8_t, 6> lastCommand {0, 0, 0, 0, 0, 0};
      std::array<uint8_t, 7> mfgAdvData {0xFF, 0xFF, 0, 0, 0, 0, 0};
      uint8_t lastScreenId = 0;
      uint32_t stateVersion = 1;
      uint32_t lightsVersion = 1;
      uint32_t switchesVersion = 1;
      uint32_t thermostatVersion = 1;
      uint32_t tempsVersion = 1;
      int16_t solarLatX10 = 460;
      int16_t solarOffsetMin = 0;
      bool hasSolarSync = false;
      uint32_t solarVersion = 0;
      bool autoAwayEnabled = true;
      bool autoAwayPendingSync = false;
      bool falseAlarmPendingSync = false;
      uint8_t lucidPendingMask = 0;
      uint32_t lucidPendingTick = 0;
      AutoAwayStatus autoAwayStatus = AutoAwayStatus::ArmedHome;
      uint32_t autoAwayVersion = 1;
    };
  }
}
