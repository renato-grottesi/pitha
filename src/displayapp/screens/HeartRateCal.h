#pragma once

#include <cstdint>
#include <littlefs/lfs.h>
#include <lvgl/lvgl.h>
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"
#include "components/heartrate/HeartRateCalTypes.h"
#include "components/heartrate/HeartRateController.h"
#include "components/datetime/DateTimeController.h"
#include "components/motor/MotorController.h"
#include "components/fs/FS.h"
#include "systemtask/SystemTask.h"
#include "systemtask/WakeLock.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {

      class HeartRateCal : public Screen {
      public:
        HeartRateCal(Controllers::HeartRateController& heartRateController,
                     Controllers::MotorController& motorController,
                     Controllers::DateTime& dateTimeController,
                     Controllers::FS& filesystem,
                     System::SystemTask& systemTask);
        ~HeartRateCal() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        void OnButtonEvent(lv_obj_t* obj, lv_event_t event);

      private:
        enum class UiState : uint8_t { Ready, Recording, EnterBeats, Done };

        static constexpr uint32_t RecordingDurationMs = 60000;
        static constexpr size_t WriteChunkSamples = 16;
        static constexpr const char* CalDirPath = "/hr_cal";
        static constexpr const char* TempFilePath = "/hr_cal/tmp.bin";

        void TransitionTo(UiState nextState);
        void BuildReadyUI();
        void BuildRecordingUI();
        void BuildEnterBeatsUI();
        void BuildDoneUI();

        bool StartRecording();
        void FinishRecording();
        void AbortRecording();
        bool SaveRecording();
        void DrainSamples(bool flushAll);
        uint16_t CountSavedRuns();
        void ClearSavedRuns();
        void UpdateBeatCountLabel();

        Controllers::HeartRateController& heartRateController;
        Controllers::MotorController& motorController;
        Controllers::DateTime& dateTimeController;
        Controllers::FS& filesystem;
        Pinetime::System::WakeLock wakeLock;

        UiState uiState = UiState::Ready;
        bool hasPendingTransition = false;
        bool pendingSave = false;
        bool pendingClear = false;
        UiState pendingState = UiState::Ready;

        uint8_t presetId = Controllers::HrCalPresetAutoAgc; // Default to live 25Hz Auto AGC pipeline
        uint16_t savedRunsCount = 0;
        bool confirmClear = false;
        uint8_t manualBeats = 70;

        // Recording state
        lfs_file_t file {};
        bool fileOpen = false;
        bool hasTempFile = false;
        TickType_t recordStartTick = 0;
        uint32_t startUnixTime = 0;
        uint32_t sampleCount = 0;
        uint32_t lastSampleDtMs = 0;
        uint32_t stockBpmSum = 0;
        uint32_t stockBpmCount = 0;
        uint8_t stockBpmLast = 0;
        uint16_t lastHrs = 0;
        uint16_t lastAls = 0;
        int lastShownSec = -1;
        uint32_t lastSavedDropped = 0;
        char lastSavedName[16] {};
        bool writeFailed = false;

        Controllers::HrCalSample writeBuf[WriteChunkSamples] {};
        size_t writeBufCount = 0;

        // LVGL handles for active state
        lv_obj_t* btnPreset = nullptr;
        lv_obj_t* labelPreset = nullptr;
        lv_obj_t* btnStart = nullptr;
        lv_obj_t* btnClear = nullptr;
        lv_obj_t* labelClear = nullptr;
        lv_obj_t* labelSavedInfo = nullptr;

        lv_obj_t* labelCountdown = nullptr;
        lv_obj_t* labelLiveStats = nullptr;
        lv_obj_t* btnCancel = nullptr;

        lv_obj_t* labelBeats = nullptr;
        lv_obj_t* btnMinus10 = nullptr;
        lv_obj_t* btnMinus1 = nullptr;
        lv_obj_t* btnPlus1 = nullptr;
        lv_obj_t* btnPlus10 = nullptr;
        lv_obj_t* btnDiscard = nullptr;
        lv_obj_t* btnSave = nullptr;
        lv_obj_t* labelSave = nullptr;

        lv_obj_t* btnNewRun = nullptr;

        lv_task_t* taskRefresh = nullptr;
      };

    }

    template <>
    struct AppTraits<Apps::HeartRateCal> {
      static constexpr Apps app = Apps::HeartRateCal;
      static constexpr const char* icon = Screens::Symbols::tachometer;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::HeartRateCal(controllers.heartRateController,
                                         controllers.motorController,
                                         controllers.dateTimeController,
                                         controllers.filesystem,
                                         *controllers.systemTask);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
