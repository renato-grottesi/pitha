#include "displayapp/screens/Twos.h"
#include "displayapp/screens/GameMenu.h"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <lvgl/lvgl.h>

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr const char* kSavePath = "/twos.sav";
  constexpr uint32_t kSaveMagic = 0x54574F31u; // "TWO1"
  constexpr uint8_t kSaveVersion = 1;

  struct SaveData {
    uint32_t magic;
    uint8_t version;
    uint8_t hasActiveGame;
    uint16_t reserved;
    uint32_t score;
    uint32_t highScore;
    uint16_t values[16];
    uint32_t checksum;
  };

  lv_design_res_t MenuDesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* game = static_cast<Twos*>(obj->user_data);
    if (game != nullptr) {
      return game->OnMenuDesign(clipArea, mode);
    }
    return LV_DESIGN_RES_OK;
  }

  void MenuEventCb(lv_obj_t* obj, lv_event_t event) {
    auto* game = static_cast<Twos*>(obj->user_data);
    if (game != nullptr) {
      game->OnMenuEvent(obj, event);
    }
  }
}

Twos::Twos(Controllers::FS& filesystem, Controllers::MotorController& motorController)
  : filesystem {filesystem}, motorController {motorController} {
  LoadSave();
  ShowMenu();
  taskRefresh = lv_task_create(RefreshTaskCallback, 50, LV_TASK_PRIO_MID, this);
}

Twos::~Twos() {
  if (saveDirty) {
    WriteSave();
  }
  lv_task_del(taskRefresh);
  CleanupViews();
}

void Twos::LoadSave() {
  SaveData data {};
  if (!GameMenu::LoadFile(filesystem, kSavePath, &data, sizeof(data))) {
    return;
  }
  if (data.magic != kSaveMagic || data.version != kSaveVersion) {
    return;
  }
  if (data.checksum != GameMenu::Checksum(&data, offsetof(SaveData, checksum))) {
    return;
  }
  highScore = data.highScore;
  hasActiveGame = (data.hasActiveGame != 0);
  if (hasActiveGame) {
    score = data.score;
    for (int row = 0; row < nRows; row++) {
      for (int col = 0; col < nCols; col++) {
        grid[row][col].value = data.values[row * nCols + col];
        grid[row][col].merged = false;
      }
    }
    if (!hasValidMove()) {
      hasActiveGame = false;
      gameOver = true;
    }
  }
}

void Twos::WriteSave() {
  SaveData data {};
  data.magic = kSaveMagic;
  data.version = kSaveVersion;
  data.hasActiveGame = (hasActiveGame && !gameOver) ? 1 : 0;
  data.score = score;
  data.highScore = highScore;
  for (int row = 0; row < nRows; row++) {
    for (int col = 0; col < nCols; col++) {
      data.values[row * nCols + col] = static_cast<uint16_t>(grid[row][col].value);
    }
  }
  data.checksum = GameMenu::Checksum(&data, offsetof(SaveData, checksum));
  GameMenu::SaveFile(filesystem, kSavePath, &data, sizeof(data));
  saveDirty = false;
}

void Twos::CleanupViews() {
  lv_obj_clean(lv_scr_act());
  menuObj = nullptr;
  gridDisplay = nullptr;
  scoreText = nullptr;
  if (stylesInitialized) {
    for (lv_style_t& cellStyle : cellStyles) {
      lv_style_reset(&cellStyle);
    }
    stylesInitialized = false;
  }
}

void Twos::ShowMenu() {
  CleanupViews();
  view = View::Menu;
  menuObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(menuObj, 0, 0);
  lv_obj_set_size(menuObj, 240, 240);
  lv_obj_set_click(menuObj, true);
  menuObj->user_data = this;
  lv_obj_set_design_cb(menuObj, MenuDesignCb);
  lv_obj_set_event_cb(menuObj, MenuEventCb);
  lv_obj_invalidate(menuObj);
}

void Twos::ShowGame(bool isNew) {
  CleanupViews();
  view = View::Playing;

  struct colorPair {
    lv_color_t bg;
    lv_color_t fg;
  };

  static constexpr colorPair colors[nColors] = {
    {LV_COLOR_MAKE(0xcd, 0xc0, 0xb4), LV_COLOR_BLACK},
    {LV_COLOR_MAKE(0xef, 0xdf, 0xc6), LV_COLOR_BLACK},
    {LV_COLOR_MAKE(0xef, 0x92, 0x63), LV_COLOR_WHITE},
    {LV_COLOR_MAKE(0xf7, 0x61, 0x42), LV_COLOR_WHITE},
    {LV_COLOR_MAKE(0x00, 0x7d, 0xc5), LV_COLOR_WHITE},
  };

  gridDisplay = lv_table_create(lv_scr_act(), nullptr);
  for (size_t i = 0; i < nColors; i++) {
    lv_style_init(&cellStyles[i]);
    lv_style_set_border_color(&cellStyles[i], LV_STATE_DEFAULT, lv_color_hex(0xbbada0));
    lv_style_set_border_width(&cellStyles[i], LV_STATE_DEFAULT, 3);
    lv_style_set_bg_opa(&cellStyles[i], LV_STATE_DEFAULT, LV_OPA_COVER);
    lv_style_set_bg_color(&cellStyles[i], LV_STATE_DEFAULT, colors[i].bg);
    lv_style_set_pad_top(&cellStyles[i], LV_STATE_DEFAULT, 29);
    lv_style_set_text_color(&cellStyles[i], LV_STATE_DEFAULT, colors[i].fg);
    lv_obj_add_style(gridDisplay, LV_TABLE_PART_CELL1 + i, &cellStyles[i]);
  }
  stylesInitialized = true;

  lv_table_set_col_cnt(gridDisplay, nCols);
  lv_table_set_row_cnt(gridDisplay, nRows);
  for (int col = 0; col < nCols; col++) {
    static constexpr int colWidth = LV_HOR_RES_MAX / nCols;
    lv_table_set_col_width(gridDisplay, col, colWidth);
    for (int row = 0; row < nRows; row++) {
      displayedValues[row][col] = 0;
      lv_table_set_cell_type(gridDisplay, row, col, 1);
      lv_table_set_cell_align(gridDisplay, row, col, LV_LABEL_ALIGN_CENTER);
    }
  }
  lv_obj_align(gridDisplay, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, 1);
  lv_obj_clean_style_list(gridDisplay, LV_TABLE_PART_BG);

  scoreText = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_width(scoreText, LV_HOR_RES);
  lv_label_set_align(scoreText, LV_ALIGN_IN_LEFT_MID);
  lv_obj_align(scoreText, nullptr, LV_ALIGN_IN_TOP_LEFT, 4, 0);
  lv_label_set_recolor(scoreText, true);

  if (isNew || !hasActiveGame) {
    resetGame();
  } else {
    gameOver = false;
    updateGridDisplay();
    updateScoreLabel();
  }
}

void Twos::Refresh() {
  if (pendingAction == PendingAction::None) {
    return;
  }
  const PendingAction action = pendingAction;
  pendingAction = PendingAction::None;
  switch (action) {
    case PendingAction::ShowMenu:
      if (saveDirty) {
        WriteSave();
      }
      ShowMenu();
      break;
    case PendingAction::ContinueGame:
      ShowGame(false);
      break;
    case PendingAction::NewGame:
      ShowGame(true);
      break;
    case PendingAction::None:
      break;
  }
}

bool Twos::OnButtonPushed() {
  if (view == View::Playing) {
    if (saveDirty) {
      WriteSave();
    }
    motorController.RunUiHaptic(10);
    ShowMenu();
    return true;
  }
  return false;
}

lv_design_res_t Twos::OnMenuDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }
  char sub[28];
  std::snprintf(sub, sizeof(sub), "SCORE %lu", static_cast<unsigned long>(score));
  GameMenu::DrawMainMenu(clipArea, "2048", "SWIPE TO MERGE", hasActiveGame, sub, highScore);
  return LV_DESIGN_RES_OK;
}

void Twos::OnMenuEvent(lv_obj_t*, lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }
  lv_indev_t* indev = lv_indev_get_act();
  if (indev == nullptr) {
    return;
  }
  lv_point_t pt {};
  lv_indev_get_point(indev, &pt);
  const auto action = GameMenu::HitTestMainMenu(pt.x, pt.y, hasActiveGame);
  if (action == GameMenu::MenuAction::Continue) {
    motorController.RunUiHaptic(12);
    pendingAction = PendingAction::ContinueGame;
  } else if (action == GameMenu::MenuAction::NewGame) {
    motorController.RunUiHaptic(16);
    pendingAction = PendingAction::NewGame;
  }
}

void Twos::updateScoreLabel() {
  if (scoreText == nullptr) {
    return;
  }
  if (gameOver) {
    lv_label_set_text_fmt(scoreText, "#FF4D6D OVER# %lu #8B949E B:%lu#", static_cast<unsigned long>(score), static_cast<unsigned long>(highScore));
  } else {
    lv_label_set_text_fmt(scoreText, "S:#FFFF00 %lu# #8B949E B:%lu#", static_cast<unsigned long>(score), static_cast<unsigned long>(highScore));
  }
}

void Twos::resetGame() {
  for (int row = 0; row < nRows; row++) {
    for (int col = 0; col < nCols; col++) {
      grid[row][col].value = 0;
      grid[row][col].merged = false;
    }
  }
  score = 0;
  hasActiveGame = true;
  gameOver = false;
  placeNewTile();
  placeNewTile();
  updateScoreLabel();
  saveDirty = true;
  WriteSave();
}

bool Twos::hasValidMove() const {
  for (int r = 0; r < nRows; ++r) {
    for (int c = 0; c < nCols; ++c) {
      const unsigned int v = grid[r][c].value;
      if (v == 0) {
        return true;
      }
      if (c + 1 < nCols && grid[r][c + 1].value == v) {
        return true;
      }
      if (r + 1 < nRows && grid[r + 1][c].value == v) {
        return true;
      }
    }
  }
  return false;
}

bool Twos::placeNewTile() {
  unsigned int emptyCells[nCells];
  unsigned int nEmpty = 0;
  for (unsigned int i = 0; i < nCells; i++) {
    const unsigned int row = i / nCols;
    const unsigned int col = i % nCols;
    if (grid[row][col].value == 0) {
      emptyCells[nEmpty] = i;
      nEmpty++;
    }
  }

  if (nEmpty == 0) {
    return false;
  }

  int random = rand() % nEmpty;
  if ((rand() % 100) < 90) {
    grid[emptyCells[random] / nCols][emptyCells[random] % nCols].value = 2;
  } else {
    grid[emptyCells[random] / nCols][emptyCells[random] % nCols].value = 4;
  }
  updateGridDisplay();
  if (!hasValidMove()) {
    gameOver = true;
    hasActiveGame = false;
    updateScoreLabel();
    saveDirty = true;
    WriteSave();
  }
  return true;
}

bool Twos::tryMerge(int newRow, int newCol, int oldRow, int oldCol) {
  if (grid[newRow][newCol].value == grid[oldRow][oldCol].value) {
    if ((newCol != oldCol) || (newRow != oldRow)) {
      if (!grid[newRow][newCol].merged) {
        grid[newRow][newCol].value *= 2;
        score += grid[newRow][newCol].value;
        if (score > highScore) {
          highScore = score;
        }
        updateScoreLabel();
        grid[oldRow][oldCol].value = 0;
        grid[newRow][newCol].merged = true;
        return true;
      }
    }
  }
  return false;
}

bool Twos::tryMove(int newRow, int newCol, int oldRow, int oldCol) {
  if (((newCol >= 0) && (newCol != oldCol)) || ((newRow >= 0) && (newRow != oldRow))) {
    grid[newRow][newCol].value = grid[oldRow][oldCol].value;
    grid[oldRow][oldCol].value = 0;
    return true;
  }
  return false;
}

bool Twos::OnTouchEvent(Pinetime::Applications::TouchEvents event) {
  if (view == View::Menu) {
    return false;
  }
  if (event == TouchEvents::LongTap) {
    pendingAction = PendingAction::ShowMenu;
    motorController.RunUiHaptic(10);
    return true;
  }
  if (gameOver) {
    return event != TouchEvents::SwipeDown;
  }

  bool validMove = false;
  for (unsigned int i = 0; i < nCells; i++) {
    grid[i / nCols][i % nCols].merged = false;
  }
  switch (event) {
    case TouchEvents::SwipeLeft:
      for (int col = 1; col < nCols; col++) {
        for (int row = 0; row < nRows; row++) {
          if (grid[row][col].value > 0) {
            int newCol = -1;
            for (int potentialNewCol = col - 1; potentialNewCol >= 0; potentialNewCol--) {
              if (grid[row][potentialNewCol].value == 0) {
                newCol = potentialNewCol;
              } else {
                if (tryMerge(row, potentialNewCol, row, col)) {
                  validMove = true;
                }
                break;
              }
            }
            if (tryMove(row, newCol, row, col)) {
              validMove = true;
            }
          }
        }
      }
      if (validMove) {
        saveDirty = true;
        motorController.RunUiHaptic(8);
        placeNewTile();
      }
      return true;
    case TouchEvents::SwipeRight:
      for (int col = nCols - 2; col >= 0; col--) {
        for (int row = 0; row < nRows; row++) {
          if (grid[row][col].value > 0) {
            int newCol = -1;
            for (int potentialNewCol = col + 1; potentialNewCol < nCols; potentialNewCol++) {
              if (grid[row][potentialNewCol].value == 0) {
                newCol = potentialNewCol;
              } else {
                if (tryMerge(row, potentialNewCol, row, col)) {
                  validMove = true;
                }
                break;
              }
            }
            if (tryMove(row, newCol, row, col)) {
              validMove = true;
            }
          }
        }
      }
      if (validMove) {
        saveDirty = true;
        motorController.RunUiHaptic(8);
        placeNewTile();
      }
      return true;
    case TouchEvents::SwipeUp:
      for (int row = 1; row < nRows; row++) {
        for (int col = 0; col < nCols; col++) {
          if (grid[row][col].value > 0) {
            int newRow = -1;
            for (int potentialNewRow = row - 1; potentialNewRow >= 0; potentialNewRow--) {
              if (grid[potentialNewRow][col].value == 0) {
                newRow = potentialNewRow;
              } else {
                if (tryMerge(potentialNewRow, col, row, col)) {
                  validMove = true;
                }
                break;
              }
            }
            if (tryMove(newRow, col, row, col)) {
              validMove = true;
            }
          }
        }
      }
      if (validMove) {
        saveDirty = true;
        motorController.RunUiHaptic(8);
        placeNewTile();
      }
      return true;
    case TouchEvents::SwipeDown:
      for (int row = nRows - 2; row >= 0; row--) {
        for (int col = 0; col < nCols; col++) {
          if (grid[row][col].value > 0) {
            int newRow = -1;
            for (int potentialNewRow = row + 1; potentialNewRow < nRows; potentialNewRow++) {
              if (grid[potentialNewRow][col].value == 0) {
                newRow = potentialNewRow;
              } else {
                if (tryMerge(potentialNewRow, col, row, col)) {
                  validMove = true;
                }
                break;
              }
            }
            if (tryMove(newRow, col, row, col)) {
              validMove = true;
            }
          }
        }
      }
      if (validMove) {
        saveDirty = true;
        motorController.RunUiHaptic(8);
        placeNewTile();
      }
      return true;
    default:
      return false;
  }
}

void Twos::updateGridDisplay() {
  if (gridDisplay == nullptr) {
    return;
  }
  for (unsigned int i = 0; i < nCells; i++) {
    const unsigned int row = i / nCols;
    const unsigned int col = i % nCols;
    const unsigned int val = grid[row][col].value;
    if (val == displayedValues[row][col]) {
      continue;
    }
    displayedValues[row][col] = val;

    if (val > 0) {
      char buffer[7];
      snprintf(buffer, sizeof(buffer), "%u", val);
      lv_table_set_cell_value(gridDisplay, row, col, buffer);
    } else {
      lv_table_set_cell_value(gridDisplay, row, col, "");
    }
    switch (val) {
      case 0:
        lv_table_set_cell_type(gridDisplay, row, col, 1);
        break;
      case 2:
      case 4:
        lv_table_set_cell_type(gridDisplay, row, col, 2);
        break;
      case 8:
      case 16:
        lv_table_set_cell_type(gridDisplay, row, col, 3);
        break;
      case 32:
      case 64:
        lv_table_set_cell_type(gridDisplay, row, col, 4);
        break;
      default:
        lv_table_set_cell_type(gridDisplay, row, col, 5);
        break;
    }
  }
}
