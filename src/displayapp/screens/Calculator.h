#pragma once

#include "displayapp/screens/Screen.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "Symbols.h"
#include <cstddef>
#include <cstdint>

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class Calculator : public Screen {
      public:
        enum class Page : uint8_t {
          Digits = 0,
          Ops = 1,
          Result = 2,
        };

        enum class Error : uint8_t {
          None = 0,
          TooLarge,
          ZeroDivision,
        };

        Calculator();
        ~Calculator() override;

        bool OnTouchEvent(TouchEvents event) override;
        void OnButtonEvent(lv_obj_t* obj, lv_event_t event);

        static constexpr int64_t kScale = 1000;
        static constexpr uint8_t kMaxDecimals = 3;
        static constexpr int64_t kMaxValue = 999999999999LL; // 999,999,999.999
        static constexpr int64_t kMinValue = -kMaxValue;

        static void FormatValue(int64_t scaled, char* buf, size_t bufSize, int8_t forceDecimals = -1);

      private:
        void BuildPage();
        void DestroyPage();
        void UpdateDisplay();
        void HandleKey(uint8_t keyId);
        void PressDigit(uint8_t digit);
        void PressDecimal();
        void PressBackspace();
        void PressOperator(char op);
        void PressPercent();
        void PressSign();
        void PressEquals();
        void PressClearAll();
        void ResetEntry();
        void Evaluate();
        void SwitchPage(Page next);

        lv_obj_t* MakeButton(lv_coord_t x,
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
                             const lv_font_t* font = nullptr);

        Page page = Page::Digits;
        Error error = Error::None;

        int64_t result = 0;
        int64_t value = 0;
        char operation = ' ';
        bool hasValue = false;
        bool hasResult = false;
        bool hasDecimal = false;
        uint8_t decimalDigits = 0;
        bool justEvaluated = false;

        char lastExpr[32] {};

        lv_obj_t* pageRoot = nullptr;
        lv_obj_t* exprBar = nullptr;
        lv_obj_t* exprLabel = nullptr;
        lv_obj_t* valueLabel = nullptr;
        lv_obj_t* dot0 = nullptr;
        lv_obj_t* dot1 = nullptr;
      };
    }

    template <>
    struct AppTraits<Apps::Calculator> {
      static constexpr Apps app = Apps::Calculator;
      static constexpr const char* icon = Screens::Symbols::calculator;

      static Screens::Screen* Create(AppControllers& /*controllers*/) {
        return new Screens::Calculator();
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
