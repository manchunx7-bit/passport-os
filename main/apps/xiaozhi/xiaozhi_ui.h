#pragma once

#include "apps/xiaozhi/xiaozhi_protocol.h"
#include <string>

namespace xiaozhi {

// UI 层只允许从"控制任务"调用；每个入口都在 LVGL 锁【内部】重新校验控件指针。
//
// 旧实现把 `if (!s_status_label || !lock())` 写在加锁之前：ui_hide() 会在持锁时
// 删除控件并把指针置空，而网络任务可能在检查通过之后、加锁之前被抢占 —— 随后拿
// 着已释放的 lv_obj 调用 lv_label_set_text()，这就是"对话过程中偶发闪退"的来源
// 之一。现在校验与使用都在同一把锁内，不存在这个窗口。

void ui_init();
void ui_show();
void ui_hide();

void ui_set_state(State state);                       // 顶部状态胶囊
void ui_set_emotion(const char *emotion);              // 服务端 llm.emotion → 表情
void ui_set_status_text(const std::string &text);      // 自定义状态文案（激活码/错误）
void ui_set_user_text(const std::string &text);        // 用户说的话（替换）
void ui_set_ai_text(const std::string &text);          // 小智回复（替换）
void ui_append_ai_text(const std::string &text);       // 小智回复（追加）

// 对话回顾:每轮结束(Speaking→Idle)提交一条,存最近 5 轮在 RAM(断电清空)。
// 长按上键进入翻看,上下翻页,确定键退出回实时。
void ui_commit_turn(void);
// 把本轮新到的一句 AI 文本累计进来。tts 的 sentence_start 是逐句替换语义,
// 只靠 ui_set_ai_text 的话历史里会只剩最后一句。
void ui_append_turn_ai(const std::string &text);
bool ui_history_toggle(void);                          // 返回 true=进入翻看,false=退出/无可翻
bool ui_history_active(void);
void ui_history_move(int delta);                       // +1 更早,-1 更新
void ui_set_hint(const std::string &text);             // 底部按键提示
void ui_clear_text();
void ui_set_volume(unsigned percent);
void ui_refresh_theme();

} // namespace xiaozhi
