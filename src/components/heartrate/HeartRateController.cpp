#include "components/heartrate/HeartRateController.h"
#include <heartratetask/HeartRateTask.h>
#include <systemtask/SystemTask.h>

using namespace Pinetime::Controllers;

void HeartRateController::Update(HeartRateController::States newState, uint8_t heartRate, uint16_t bpmTenth) {
  this->state = newState;
  if (this->heartRate != heartRate) {
    this->heartRate = heartRate;
    if (service != nullptr) {
      service->OnNewHeartRateValue(heartRate);
    }
  }
  if (newState == States::Running && heartRate > 0U) {
    const SampleCallback cb = sampleCallback.load(std::memory_order_acquire);
    if (cb != nullptr) {
      const uint16_t tenth = (bpmTenth > 0U) ? bpmTenth : static_cast<uint16_t>(heartRate) * 10U;
      cb(sampleCallbackCtx, tenth);
    }
  }
}

void HeartRateController::SetKeepRunningWhileSleeping(bool keepRunning) {
  keepRunningWhileSleeping.store(keepRunning, std::memory_order_release);
  if (!keepRunning && task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::SleepHoldReleased);
  }
}

void HeartRateController::RefreshInterval() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::RefreshInterval);
  }
}

void HeartRateController::SetSampleCallback(SampleCallback cb, void* ctx) {
  if (cb != nullptr) {
    sampleCallbackCtx = ctx;
    sampleCallback.store(cb, std::memory_order_release);
  } else {
    sampleCallback.store(nullptr, std::memory_order_release);
  }
}

void HeartRateController::Enable() {
  if (task != nullptr) {
    state = States::NotEnoughData;
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::Enable);
  }
}

void HeartRateController::Disable() {
  if (task != nullptr) {
    state = States::Stopped;
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::Disable);
  }
}

#ifdef PINETIME_ENABLE_HR_CAL
void HeartRateController::StartCalibration(uint8_t presetId) {
  if (task != nullptr) {
    if (presetId >= NumHrCalPresets) {
      presetId = 0;
    }
    calPresetId.store(presetId, std::memory_order_release);
    calHead.store(0, std::memory_order_relaxed);
    calTail.store(0, std::memory_order_relaxed);
    calDropped.store(0, std::memory_order_relaxed);
    calibrating.store(true, std::memory_order_release);
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StartCalibration);
  }
}

void HeartRateController::StopCalibration() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StopCalibration);
  }
}

bool HeartRateController::PushCalSample(const HrCalSample& sample) {
  const uint16_t head = calHead.load(std::memory_order_relaxed);
  const uint16_t nextHead = static_cast<uint16_t>((head + 1U) % CalRingCapacity);
  if (nextHead == calTail.load(std::memory_order_acquire)) {
    calDropped.fetch_add(1U, std::memory_order_relaxed);
    return false;
  }
  calRing[head] = sample;
  calHead.store(nextHead, std::memory_order_release);
  return true;
}

bool HeartRateController::PopCalSample(HrCalSample& sample) {
  const uint16_t tail = calTail.load(std::memory_order_relaxed);
  if (tail == calHead.load(std::memory_order_acquire)) {
    return false;
  }
  sample = calRing[tail];
  calTail.store(static_cast<uint16_t>((tail + 1U) % CalRingCapacity), std::memory_order_release);
  return true;
}
#endif

void HeartRateController::SetHeartRateTask(Pinetime::Applications::HeartRateTask* task) {
  this->task = task;
}

void HeartRateController::SetService(Pinetime::Controllers::HeartRateService* service) {
  this->service = service;
}
