#include "Calculator.h"
#include "displayapp/screens/BentoUi.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace Pinetime::Applications::Screens;

namespace {
  enum KeyId : uint8_t {
    kKeyDigit0 = 0,
    kKeyDigit9 = 9,
    kKeyDot = 10,
    kKeyBack = 11,
    kKeyAdd = 12,
    kKeySub = 13,
    kKeyMul = 14,
    kKeyDiv = 15,
    kKeyPercent = 16,
    kKeySign = 17,
    kKeyClear = 18,
    kKeyEquals = 19,
    kKeyGoDigits = 20,
    kKeyGoOps = 21,
  };

  void ButtonEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_SHORT_CLICKED) {
      return;
    }
    auto* calc = static_cast<Calculator*>(lv_obj_get_user_data(obj));
    if (calc != nullptr) {
      calc->OnButtonEvent(obj, event);
    }
  }

  // Integer division rounding half away from zero
  int64_t DivRound(int64_t num, int64_t den) {
    if (den == 0) {
      return 0;
    }
    const bool neg = (num < 0) != (den < 0);
    const uint64_t anum = static_cast<uint64_t>(num < 0 ? -num : num);
    const uint64_t aden = static_cast<uint64_t>(den < 0 ? -den : den);
    const uint64_t q = (anum + aden / 2U) / aden;
    return neg ? -static_cast<int64_t>(q) : static_cast<int64_t>(q);
  }
}

Calculator::Calculator() {
  BentoUi::SetScreenBg();
  BuildPage();
}

Calculator::~Calculator() {
  DestroyPage();
  lv_obj_clean(lv_scr_act());
}

void Calculator::DestroyPage() {
  if (pageRoot != nullptr) {
    lv_obj_del(pageRoot);
    pageRoot = nullptr;
  }
  exprBar = nullptr;
  exprLabel = nullptr;
  valueLabel = nullptr;
  dot0 = nullptr;
  dot1 = nullptr;
}

lv_obj_t* Calculator::MakeButton(lv_coord_t x,
                                 lv_coord_t y,
                                 lv_coord_t w,
                                 lv_coord_t h,
                                 lv_coord_t radius,
                                 lv_color_t bg,
                                 lv_color_t border,
                                 uint8_t borderW,
                                 const char* text,
                                 lv_color_t textColor,
                                 uint8_t keyId,
                                 const lv_font_t* font) {
  lv_obj_t* btn = BentoUi::MakeLabeledButton(pageRoot, x, y, w, h, radius, bg, border, borderW, text, textColor, font, this, ButtonEventCb);
  lv_obj_t* lbl = lv_obj_get_child(btn, nullptr);
  if (lbl != nullptr) {
    lv_obj_set_user_data(lbl, reinterpret_cast<lv_obj_user_data_t>(static_cast<uintptr_t>(keyId)));
  }
  return btn;
}

void Calculator::BuildPage() {
  DestroyPage();

  pageRoot = BentoUi::MakeCard(lv_scr_act(), 0, 0, LV_HOR_RES, LV_VER_RES, 0, BentoUi::kScreenBg, BentoUi::kScreenBg, 0);

  if (page == Page::Result) {
    lv_obj_t* card =
      BentoUi::MakeCard(pageRoot, 4, 4, 232, 114, 14, BentoUi::kResultBg, (error == Error::None) ? BentoUi::kGreen : BentoUi::kCoral, 2);

    exprLabel = BentoUi::MakeLabel(card, "", BentoUi::kMuted, &jetbrains_mono_14, false);
    lv_obj_set_pos(exprLabel, 12, 12);

    valueLabel = BentoUi::MakeLabel(card, "", (error == Error::None) ? BentoUi::kGreen : BentoUi::kCoral, nullptr, false);
    lv_label_set_align(valueLabel, LV_LABEL_ALIGN_RIGHT);
    lv_obj_set_width(valueLabel, 212);

    MakeButton(6, 130, 112, 50, 10, BentoUi::kSurface, BentoUi::kBorder, 1, "< DIGITS", LV_COLOR_WHITE, kKeyGoDigits, &jetbrains_mono_14);
    MakeButton(122, 130, 112, 50, 10, BentoUi::kSurface2, BentoUi::kAmber, 1, "OPS >", BentoUi::kAmber, kKeyGoOps, &jetbrains_mono_14);
    MakeButton(6, 188, 228, 46, 10, BentoUi::kCoralBg, BentoUi::kCoral, 1, "AC (CLEAR)", BentoUi::kCoral, kKeyClear, &jetbrains_mono_bold_20);

    UpdateDisplay();
    return;
  }

  exprBar = BentoUi::MakeCard(pageRoot, 4, 3, 232, 43, 8, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
  lv_obj_set_click(exprBar, true);
  lv_obj_set_user_data(exprBar, this);
  lv_obj_set_event_cb(exprBar, ButtonEventCb);

  exprLabel = BentoUi::MakeLabel(exprBar, "", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_obj_set_pos(exprLabel, 8, 5);

  dot0 = BentoUi::MakeDot(exprBar, 109, 5, 6, page == Page::Digits);
  dot1 = BentoUi::MakeDot(exprBar, 120, 5, 6, page == Page::Ops);

  valueLabel = BentoUi::MakeLabel(exprBar, "", LV_COLOR_WHITE, &jetbrains_mono_bold_20, false);
  lv_label_set_align(valueLabel, LV_LABEL_ALIGN_RIGHT);
  lv_label_set_long_mode(valueLabel, LV_LABEL_LONG_CROP);
  lv_obj_set_size(valueLabel, 216, 22);
  lv_obj_set_pos(valueLabel, 8, 18);

  if (page == Page::Digits) {
    struct DigitSpec {
      const char* label;
      uint8_t keyId;
      bool isBack;
    };
    static constexpr DigitSpec kKeys[4][3] = {
      {{"7", 7, false}, {"8", 8, false}, {"9", 9, false}},
      {{"4", 4, false}, {"5", 5, false}, {"6", 6, false}},
      {{"1", 1, false}, {"2", 2, false}, {"3", 3, false}},
      {{".", kKeyDot, false}, {"0", 0, false}, {Symbols::backspace, kKeyBack, true}},
    };
    constexpr lv_coord_t kw = 76;
    constexpr lv_coord_t kh = 44;
    for (int r = 0; r < 4; ++r) {
      for (int c = 0; c < 3; ++c) {
        const auto& k = kKeys[r][c];
        const lv_coord_t x = static_cast<lv_coord_t>(3 + c * (kw + 3));
        const lv_coord_t y = static_cast<lv_coord_t>(51 + r * (kh + 3));
        MakeButton(x,
                   y,
                   kw,
                   kh,
                   9,
                   k.isBack ? BentoUi::kCoralBg : BentoUi::kSurface,
                   k.isBack ? BentoUi::kCoral : BentoUi::kBorder,
                   1,
                   k.label,
                   k.isBack ? BentoUi::kCoral : LV_COLOR_WHITE,
                   k.keyId,
                   &jetbrains_mono_bold_20);
      }
    }
  } else {
    struct OpSpec {
      const char* label;
      uint8_t keyId;
      lv_color_t bg;
      lv_color_t accent;
      uint8_t borderW;
    };
    const OpSpec kOps[4][2] = {
      {{"+", kKeyAdd, BentoUi::kSurface2, BentoUi::kAmber, 1}, {"-", kKeySub, BentoUi::kSurface2, BentoUi::kAmber, 1}},
      {{"*", kKeyMul, BentoUi::kSurface2, BentoUi::kCyan, 1}, {"/", kKeyDiv, BentoUi::kSurface2, BentoUi::kCyan, 1}},
      {{"%", kKeyPercent, BentoUi::kSurface2, BentoUi::kIndigo, 1}, {"+/-", kKeySign, BentoUi::kSurface2, BentoUi::kIndigo, 1}},
      {{"AC", kKeyClear, BentoUi::kCoralBg, BentoUi::kCoral, 1}, {"=", kKeyEquals, BentoUi::kGreenBg, BentoUi::kGreen, 2}},
    };
    constexpr lv_coord_t ow = 114;
    constexpr lv_coord_t oh = 44;
    for (int r = 0; r < 4; ++r) {
      for (int c = 0; c < 2; ++c) {
        const auto& op = kOps[r][c];
        const lv_coord_t x = static_cast<lv_coord_t>(4 + c * (ow + 4));
        const lv_coord_t y = static_cast<lv_coord_t>(51 + r * (oh + 3));
        MakeButton(x, y, ow, oh, 10, op.bg, op.accent, op.borderW, op.label, op.accent, op.keyId, &jetbrains_mono_bold_20);
      }
    }
  }

  UpdateDisplay();
}

void Calculator::FormatValue(int64_t scaled, char* buf, size_t bufSize, int8_t forceDecimals) {
  if (bufSize == 0) {
    return;
  }
  const bool neg = (scaled < 0);
  const uint64_t absVal = static_cast<uint64_t>(neg ? -scaled : scaled);
  const auto intPart = static_cast<unsigned long>(absVal / static_cast<uint64_t>(kScale));
  auto fracPart = static_cast<unsigned long>(absVal % static_cast<uint64_t>(kScale));

  if (forceDecimals == 0) {
    std::snprintf(buf, bufSize, "%s%lu.", neg ? "-" : "", intPart);
    return;
  }
  if (forceDecimals > 0) {
    uint8_t dec = static_cast<uint8_t>(forceDecimals > kMaxDecimals ? kMaxDecimals : forceDecimals);
    for (uint8_t i = dec; i < kMaxDecimals; ++i) {
      fracPart /= 10U;
    }
    std::snprintf(buf, bufSize, "%s%lu.%0*lu", neg ? "-" : "", intPart, static_cast<int>(dec), fracPart);
    return;
  }
  if (fracPart == 0) {
    std::snprintf(buf, bufSize, "%s%lu", neg ? "-" : "", intPart);
    return;
  }
  int width = static_cast<int>(kMaxDecimals);
  while (width > 0 && (fracPart % 10U) == 0) {
    fracPart /= 10U;
    --width;
  }
  std::snprintf(buf, bufSize, "%s%lu.%0*lu", neg ? "-" : "", intPart, width, fracPart);
}

void Calculator::UpdateDisplay() {
  if (exprLabel == nullptr || valueLabel == nullptr) {
    return;
  }

  char valBuf[24];
  char exprBuf[32];

  if (error == Error::TooLarge) {
    std::snprintf(valBuf, sizeof(valBuf), "overflow");
  } else if (error == Error::ZeroDivision) {
    std::snprintf(valBuf, sizeof(valBuf), "div by 0");
  } else if (page == Page::Result) {
    FormatValue(result, valBuf, sizeof(valBuf));
  } else if (hasValue || hasDecimal) {
    FormatValue(value, valBuf, sizeof(valBuf), hasDecimal ? static_cast<int8_t>(decimalDigits) : -1);
  } else if (hasResult) {
    FormatValue(result, valBuf, sizeof(valBuf));
  } else {
    std::snprintf(valBuf, sizeof(valBuf), "0");
  }

  if (page == Page::Result) {
    lv_label_set_text(exprLabel, lastExpr);
    const size_t len = std::strlen(valBuf);
    const bool useBigFont = (error == Error::None && len <= 8);
    lv_obj_set_style_local_text_font(valueLabel,
                                     LV_LABEL_PART_MAIN,
                                     LV_STATE_DEFAULT,
                                     useBigFont ? &jetbrains_mono_42 : &jetbrains_mono_bold_20);
    lv_label_set_text(valueLabel, valBuf);
    lv_obj_align(valueLabel, lv_obj_get_parent(valueLabel), LV_ALIGN_IN_RIGHT_MID, -12, useBigFont ? 14 : 12);
    return;
  }

  if (operation != ' ') {
    char resBuf[20];
    FormatValue(result, resBuf, sizeof(resBuf));
    std::snprintf(exprBuf, sizeof(exprBuf), "%s %c", resBuf, operation);
  } else {
    exprBuf[0] = '\0';
  }
  lv_label_set_text(exprLabel, exprBuf);
  lv_label_set_text(valueLabel, valBuf);
  lv_obj_set_style_local_text_color(valueLabel,
                                   LV_LABEL_PART_MAIN,
                                   LV_STATE_DEFAULT,
                                   (error != Error::None) ? BentoUi::kCoral : ((!hasValue && hasResult && operation != ' ') ? BentoUi::kCyan : LV_COLOR_WHITE));
}

void Calculator::SwitchPage(Page next) {
  if (next == page) {
    return;
  }
  page = next;
  BuildPage();
}

bool Calculator::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::SwipeLeft) {
    if (page == Page::Digits) {
      SwitchPage(Page::Ops);
    } else if (page == Page::Result) {
      SwitchPage(Page::Ops);
    }
    return true;
  }
  if (event == TouchEvents::SwipeRight) {
    if (page == Page::Ops) {
      SwitchPage(Page::Digits);
    } else if (page == Page::Result) {
      SwitchPage(Page::Digits);
    }
    return true;
  }
  return false;
}

void Calculator::OnButtonEvent(lv_obj_t* obj, lv_event_t /*event*/) {
  if (obj == exprBar) {
    SwitchPage((page == Page::Digits) ? Page::Ops : Page::Digits);
    return;
  }
  lv_obj_t* lbl = lv_obj_get_child(obj, nullptr);
  if (lbl == nullptr) {
    return;
  }
  const uint8_t keyId = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lbl)));
  HandleKey(keyId);
}

void Calculator::HandleKey(uint8_t keyId) {
  if (keyId <= kKeyDigit9) {
    PressDigit(keyId);
    return;
  }
  switch (keyId) {
    case kKeyDot:
      PressDecimal();
      break;
    case kKeyBack:
      PressBackspace();
      break;
    case kKeyAdd:
      PressOperator('+');
      break;
    case kKeySub:
      PressOperator('-');
      break;
    case kKeyMul:
      PressOperator('*');
      break;
    case kKeyDiv:
      PressOperator('/');
      break;
    case kKeyPercent:
      PressPercent();
      break;
    case kKeySign:
      PressSign();
      break;
    case kKeyClear:
      PressClearAll();
      break;
    case kKeyEquals:
      PressEquals();
      break;
    case kKeyGoDigits:
      if (justEvaluated || error != Error::None) {
        PressClearAll();
      } else {
        SwitchPage(Page::Digits);
      }
      break;
    case kKeyGoOps:
      if (error != Error::None) {
        PressClearAll();
      } else {
        justEvaluated = false;
        SwitchPage(Page::Ops);
      }
      break;
    default:
      break;
  }
}

void Calculator::ResetEntry() {
  value = 0;
  hasValue = false;
  hasDecimal = false;
  decimalDigits = 0;
}

void Calculator::PressDigit(uint8_t digit) {
  if (error != Error::None || justEvaluated) {
    PressClearAll();
  }
  const int64_t sign = (value < 0) ? -1 : 1;
  if (hasDecimal) {
    if (decimalDigits < kMaxDecimals) {
      int64_t factor = kScale;
      for (uint8_t i = 0; i <= decimalDigits; ++i) {
        factor /= 10;
      }
      value += sign * static_cast<int64_t>(digit) * factor;
      ++decimalDigits;
      hasValue = true;
    }
  } else {
    const int64_t intPart = (value < 0 ? -value : value) / kScale;
    if (intPart < 100000000LL) {
      value = sign * ((intPart * 10LL + static_cast<int64_t>(digit)) * kScale);
      hasValue = true;
    }
  }
  UpdateDisplay();
}

void Calculator::PressDecimal() {
  if (error != Error::None || justEvaluated) {
    PressClearAll();
  }
  if (!hasDecimal) {
    hasDecimal = true;
    decimalDigits = 0;
    hasValue = true;
  }
  UpdateDisplay();
}

void Calculator::PressBackspace() {
  if (error != Error::None || justEvaluated) {
    PressClearAll();
    return;
  }
  if (hasDecimal) {
    if (decimalDigits > 0) {
      --decimalDigits;
      int64_t keepStep = kScale;
      for (uint8_t i = 0; i < decimalDigits; ++i) {
        keepStep /= 10;
      }
      value = (value / keepStep) * keepStep;
    } else {
      hasDecimal = false;
    }
  } else if (hasValue && value != 0) {
    const int64_t sign = (value < 0) ? -1 : 1;
    const int64_t intPart = (value < 0 ? -value : value) / kScale;
    value = sign * ((intPart / 10LL) * kScale);
    if (value == 0) {
      hasValue = false;
    }
  } else {
    ResetEntry();
  }
  UpdateDisplay();
}

void Calculator::PressOperator(char op) {
  if (error != Error::None) {
    PressClearAll();
    return;
  }
  justEvaluated = false;
  if (hasValue) {
    if (operation != ' ') {
      Evaluate();
      if (error != Error::None) {
        std::snprintf(lastExpr, sizeof(lastExpr), "Error");
        SwitchPage(Page::Result);
        return;
      }
    } else {
      result = value;
      hasResult = true;
    }
    ResetEntry();
  } else if (!hasResult) {
    result = 0;
    hasResult = true;
  }
  operation = op;
  // Auto-return to Digits so entering the second operand needs zero extra swipes
  SwitchPage(Page::Digits);
}

void Calculator::PressPercent() {
  if (error != Error::None) {
    return;
  }
  if (!hasValue && hasResult) {
    value = result;
    hasValue = true;
    hasResult = false;
  }
  if (operation == '+' || operation == '-') {
    // e.g. 120 + 15% => value = 120 * 15 / 100 = 18
    const uint64_t absRes = static_cast<uint64_t>(result < 0 ? -result : result);
    const uint64_t absVal = static_cast<uint64_t>(value < 0 ? -value : value);
    if (absRes != 0 && absVal > (static_cast<uint64_t>(kMaxValue) * 100ULL * static_cast<uint64_t>(kScale)) / absRes) {
      error = Error::TooLarge;
      UpdateDisplay();
      return;
    }
    const int64_t pctScaled = (result / kScale) * value + DivRound((result % kScale) * value, kScale);
    value = DivRound(pctScaled, 100LL);
  } else {
    value = DivRound(value, 100);
  }
  hasDecimal = (value % kScale) != 0;
  decimalDigits = 0;
  if (hasDecimal) {
    int64_t frac = (value < 0 ? -value : value) % kScale;
    decimalDigits = kMaxDecimals;
    while (decimalDigits > 1 && (frac % 10) == 0) {
      frac /= 10;
      --decimalDigits;
    }
  }
  hasValue = true;
  justEvaluated = false;
  SwitchPage(Page::Digits);
}

void Calculator::PressSign() {
  if (error != Error::None) {
    return;
  }
  if (justEvaluated || (!hasValue && hasResult && operation == ' ')) {
    result = -result;
    UpdateDisplay();
    return;
  }
  value = -value;
  UpdateDisplay();
}

void Calculator::PressEquals() {
  if (error != Error::None) {
    PressClearAll();
    return;
  }
  char resBuf[20];
  char valBuf[20];
  if (operation != ' ') {
    FormatValue(result, resBuf, sizeof(resBuf));
    const int64_t rhs = hasValue ? value : result;
    FormatValue(rhs, valBuf, sizeof(valBuf));
    std::snprintf(lastExpr, sizeof(lastExpr), "%s %c %s =", resBuf, operation, valBuf);
    if (!hasValue) {
      value = result;
    }
    Evaluate();
  } else {
    const int64_t shown = hasValue ? value : result;
    FormatValue(shown, resBuf, sizeof(resBuf));
    std::snprintf(lastExpr, sizeof(lastExpr), "%s =", resBuf);
    result = shown;
    hasResult = true;
  }
  ResetEntry();
  operation = ' ';
  justEvaluated = true;
  SwitchPage(Page::Result);
}

void Calculator::PressClearAll() {
  result = 0;
  operation = ' ';
  hasResult = false;
  justEvaluated = false;
  error = Error::None;
  lastExpr[0] = '\0';
  ResetEntry();
  if (page == Page::Digits) {
    UpdateDisplay();
  } else {
    SwitchPage(Page::Digits);
  }
}

void Calculator::Evaluate() {
  switch (operation) {
    case '+':
      if ((result > 0 && value > kMaxValue - result) || (result < 0 && value < kMinValue - result)) {
        error = Error::TooLarge;
        return;
      }
      result += value;
      break;
    case '-':
      if ((result < 0 && value > kMaxValue + result) || (result > 0 && value < kMinValue + result)) {
        error = Error::TooLarge;
        return;
      }
      result -= value;
      break;
    case '*': {
      if (result == 0 || value == 0) {
        result = 0;
        break;
      }
      const int64_t absR = (result < 0) ? -result : result;
      const int64_t absV = (value < 0) ? -value : value;
      if (absV > (kMaxValue / absR) * kScale) {
        error = Error::TooLarge;
        return;
      }
      const int64_t rInt = result / kScale;
      const int64_t rFrac = result % kScale;
      const int64_t vInt = value / kScale;
      const int64_t vFrac = value % kScale;
      const int64_t res = rInt * vInt * kScale + rInt * vFrac + rFrac * vInt + DivRound(rFrac * vFrac, kScale);
      if (res > kMaxValue || res < kMinValue) {
        error = Error::TooLarge;
        return;
      }
      result = res;
      break;
    }
    case '/': {
      if (value == 0) {
        error = Error::ZeroDivision;
        return;
      }
      const int64_t absR = (result < 0) ? -result : result;
      const int64_t absV = (value < 0) ? -value : value;
      if (absR > kMaxValue / kScale) {
        // Compute (result * kScale) / value without intermediate overflow
        const bool neg = (result < 0) != (value < 0);
        const uint64_t q = static_cast<uint64_t>(absR) / static_cast<uint64_t>(absV);
        const uint64_t rem = static_cast<uint64_t>(absR) % static_cast<uint64_t>(absV);
        if (q > static_cast<uint64_t>(kMaxValue) / static_cast<uint64_t>(kScale)) {
          error = Error::TooLarge;
          return;
        }
        const uint64_t scaledQ = q * static_cast<uint64_t>(kScale) + (rem * static_cast<uint64_t>(kScale)) / static_cast<uint64_t>(absV);
        if (scaledQ > static_cast<uint64_t>(kMaxValue)) {
          error = Error::TooLarge;
          return;
        }
        result = neg ? -static_cast<int64_t>(scaledQ) : static_cast<int64_t>(scaledQ);
        break;
      }
      result = DivRound(result * kScale, value);
      if (result > kMaxValue || result < kMinValue) {
        error = Error::TooLarge;
      }
      break;
    }
    default:
      result = value;
      break;
  }
  hasResult = true;
}
