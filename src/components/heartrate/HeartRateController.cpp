#include "components/heartrate/HeartRateController.h"
#include <heartratetask/HeartRateTask.h>
#include <systemtask/SystemTask.h>

using namespace Pinetime::Controllers;

void HeartRateController::Update(HeartRateController::States newState, uint8_t heartRate) {
  this->state = newState;
  if (this->heartRate != heartRate) {
    this->heartRate = heartRate;
    service->OnNewHeartRateValue(heartRate);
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
