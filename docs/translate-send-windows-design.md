# 输入框「翻译并英文发送」(A文) 按钮 —— Windows 桌面端实现设计

> 对应规格：`translate-send-agent-spec.md`（iOS 端已真机验证的行为规格）。
> 本设计基于 tdesktop `dev` 分支源码逐点核对（本仓库 checkout），所有文件/行号均为
> 当前 `dev` 分支真实位置，实现时若行号漂移以符号名为准。
> 平台决策已由用户确认（v2.1，2026-12）：**腾讯 Hy-MT3-1.8B（Apache-2.0，官方 GGUF，
> Q4_K_M ≈ 1.1GB）+ llama.cpp 运行时，首次使用时经用户确认后下载模型；完全免费、
> 翻译内容不出本机。**（v2 初稿选 Hy-MT2-1.8B，M1 冒烟前核实官方已推出第三代
> Hy-MT3——同样 1.8B/Q4_K_M 档位与 Apache-2.0 许可，官方称更准、更稳、覆盖
> 102 语言，故直接采用 Hy-MT3。）

## 0. 已确认的平台决策

| 决策项 | 结论 |
|---|---|
| 翻译模型 | **Hy-MT3-1.8B**（Tencent，2026 开源第三代）：翻译专精「快思考」模型，102 语言；官方称 1.8B 综合表现超过微软/豆包等商业翻译 API |
| 量化档位 | 官方 GGUF **Q4_K_M**（`Hy-MT3-1.8B-Q4_K_M.gguf`，1080.6MB），质量优先 |
| 许可证 | 模型 **Apache-2.0**、llama.cpp **MIT**——可随软件分发，无旧代 Hunyuan 社区许可的地域/月活限制 |
| 翻译来源 | 完全本地离线推理（llama.cpp CPU），内容不经过任何云端 |
| 费用 | 全部免费，零 API 费用 |
| 模型分发 | **首次点击 A文 时**：弹窗确认（体积/来源/离线说明）→ 下载（可断点续传、可取消）→ 完成后**自动重试翻译一次**（与 iOS「语言包缺失→下载→自动重试」行为一一对应） |
| 翻译方向 | zh → en 单向（模型本身 33 语互译，后续可扩展） |
| 保底方案 | OPUS-MT zh-en + CTranslate2（约 70MB）作为备选引擎档位，接口已隔离，可随时切换 |

**候选模型排查结论（2026-12 核实）**：
- ~~HY-MT1.5-1.8B / Hunyuan-MT-7B~~：腾讯社区许可——许可不适用于欧盟/英国/韩国，
  月活超 1 亿的产品需另行授权，分发有附加条件 → 不采用。
- ~~NLLB-200-distilled-600M~~：CC-BY-NC-4.0，禁止商用 → 不采用。
- ~~Qwen-MT（qwen-mt-flash/plus/lite）~~：仅阿里云 API，无开源权重 → 违反离线要求。
- ~~MADLAD-400-3B~~：体积大且 CTranslate2 对 T5 架构支持存疑 → 不采用。
- ~~Hy-MT2-1.8B~~：可用，但官方已推出换代 Hy-MT3（同许可同档位、更准、102 语言）→
  直接采用 **Hy-MT3-1.8B**（HF `tencent/Hy-MT3-1.8B`，LICENSE.txt 为 Apache-2.0）+
  官方 `tencent/Hy-MT3-1.8B-GGUF`（llama.cpp 直接可用，另有 Q8_0 更高质量档备选）。

**仓库现状（已核实）**：`platform/win/translate_provider_win.h` 目前是内联空壳
（`IsTranslateProviderAvailable()` 恒 false、`CreateTranslateProvider()` 恒 nullptr），
Windows 上消息翻译条默认回落到 MTProto 云端 `messages.translateText`
（`lang/translate_provider.cpp:34-46` 的工厂链：URL 模板 → 平台提供者 → 云端）。
本设计把 Windows 平台提供者做成真实现（本地引擎），**A文 按钮只允许使用本地引擎**，
绝不走到云端分支。

## 1. iOS 语义 → 桌面端映射总表

| iOS（规格 §3/§4） | 桌面端对应物（已核实位置） |
|---|---|
| `translateSendButtonPressed()` 入口 | `ComposeControls` 内新增 `translateSendButtonPressed()`（`history_view_compose_controls.cpp`） |
| 发送按钮容器（§4.1，防裁切） | 同一容器 = `HistoryView::ComposeControls` 的 `_wrap`（`Ui::RpWidget`）。`_send`、`_aiButton`、`_field` 全部是 `_wrap` 的 child（L1261-1293）。新按钮同为 `Ui::CreateChild<>(_wrap.get(), ...)`，由 `updateControlsGeometry()` 统一布局 —— 不做独立浮层 |
| `unmarkText` 提交标记文本（§4.6） | `QGuiApplication::inputMethod()->commit()`（仓库先例 `ui/controls/ton_common.cpp:381`）。桌面端对应的是拼音/注音 IME 组合态；语音听写态桌面端不存在（录音中按钮直接隐藏） |
| emoji 摘出/接回（§4.2） | 扫描循环用 `Ui::Emoji::Find(ch, end, &length)`（仓库惯例 `history_view_bot_menu_button.cpp:45`；纯 emoji 判定惯例 `api/api_sending.cpp SendDice()` L845-852）。摘出后翻译纯文字，emoji 以空格分隔追加在译文末尾 |
| CJK 硬判定强制 zh（§4.3） | 自实现扫描：含 U+3400–9FFF 或 U+F900–FAFF 任一汉字 → 强制 zh；不依赖检测器 |
| 语言检测器（非 CJK 参考） | `Platform::Language::Recognize(text)`（`spellcheck/platform/platform_language.h`，Linux 平台提供者已用：`platform/linux/translate_provider_linux.cpp:50`） |
| 本地翻译服务 + 15s 超时 + `reset()`（§4.4） | 新增 `Translate::SendService`（见 §5）：单 in-flight + generation 计数（先例 `ComposeAiRewrite::_generation/drop()`，`history_view_compose_ai_rewrite.cpp` L352-370）+ worker 线程上中止生成/销毁重建引擎会话（llama.cpp 支持 abort 回调，可真正中断推理） |
| 语言包缺失 → 下载提示 → 自动重试一次（§3 步骤 4） | **桌面端为真实流程**：首次点击时模型未下载 → 确认弹窗（体积/来源/离线声明）→ 下载（断点续传、可取消）→ 下载完成自动重试翻译一次；取消下载 → 按钮恢复、输入框内容原样保留 |
| 译文同步替换输入框（§4.5） | `ComposeControls::setFieldText(TextWithTags, TextUpdateEvent::SaveDraft, Ui::InputField::HistoryAction::NewEntry)`（L2674-2691，AI 改写 apply 用同一函数：L5874-5879）。**同步生效**，随后立即发送，无异步回写 |
| `sendButtonPressed()` 既有发送路径 | 不另组消息。点击后的发送 = 发送按钮点击完全相同的 rpl 事件链（见 §4）：合并进 `sendContentRequests()` 的 `rpl::merge`（L2245-2252）→ `sendRequests()`（L2268，含付费星星校验）→ `ChatWidget` 消费者（`history_view_chat_section.cpp:1717-1720`）→ `ChatWidget::send()` → `sendTextWithTags()`（L2833，含 `GetErrorForSending` 慢速模式/限制/付费确认）→ 成功后 `_composeControls->clear()`（L2826-2829） |
| 失败 → 抖动 + 错误震动 + 内容保留（§2/§3） | 抖动动画 + toast 错误提示（Windows 无触觉反馈，用 toast+提示音替代）；输入框内容不动 |
| 成功零日志，失败日志 32KB 上限（§4.7） | 独立小文件 `tdata/translate_send_errors.log`，仅 error 级，32KB 硬上限，超限清空重来 |
| 显隐排除：媒体草稿/转发/媒体编辑/录音/展开布局（§2） | 见 §3 显隐条件表（转发在桌面端走独立 forward panel，不经过输入框，天然排除） |

**刻意差异（非疏漏）**：
1. iOS 发送按钮随文字出现/消失；桌面端发送按钮常驻、随文字在「麦克风⇄发送」间切换
   （`computeSendButtonType()` L5307，`updateSendButtonType()` L5397）。因此 A文 的
   缩放+淡入动画由按钮自绘（仿 `ComposeAiButton` 的 `shownValue` + `Animations::Simple`），
   但**触发点与发送按钮状态切换写在同一处**（`updateSendButtonType()` 末尾统一调用
   `updateTranslateSendVisibility()`），保证「同一时机」语义。
2. A文 第一版仅在 Normal 模式（`baseSendButtonType() == Type::Send`）显示；Scheduled
   模式留作后续扩展。

## 2. 翻译引擎设计（Windows 离线）

### 2.1 组件与许可

| 组件 | 用途 | 许可 |
|---|---|---|
| [llama.cpp](https://github.com/ggml-org/llama.cpp)（静态链接，CPU 后端） | GGUF 推理运行时；支持生成中断（abort 回调）、多线程 | MIT |
| [Hy-MT3-1.8B-GGUF `Q4_K_M`](https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF) | zh→en（102 语）翻译模型，1080.6MB | Apache-2.0 |
| （备选档）OPUS-MT zh-en + CTranslate2 + sentencepiece | 小体积备选引擎（约 70MB），接口相同可切换 | 宽松 |

模型特性：翻译专精（非通用 LLM），「快思考」直出译文（无长推理链），普通 CPU
单条消息（一条聊天消息长度）翻译预计 <1–2 秒，15s 超时余量充足。

### 2.2 模型获取与缓存（首次使用时下载）

- **存放位置**：用户数据目录 `cWorkingDir() + "translatemodels/"`（tdata 同级，
  不放 Program Files 的应用目录以免只读问题），可随会话清理。
- **下载源列表**（逐源尝试，均为免费公开渠道）：
  1. GitHub Releases（官方或本项目自建 mirror，全球可达）；
  2. HuggingFace `tencent/Hy-MT3-1.8B-GGUF`（部分地区不可达，作备选）。
- **下载实现**：`QtNetwork`（`QNetworkReply`），支持断点续传（HTTP Range）、
  进度回调（弹窗内进度条）、取消。
- **完整性校验**：模型清单 `manifest.json`（随构建发布：`{ "model": "Hy-MT3-1.8B",
  "quant": "Q4_K_M", "version": N, "sha256": ..., "size": ... }`），下载完成后校验
  sha256，不符即删重下。
- **确认弹窗**（iOS「系统下载提示」的桌面等价物）：标题「下载离线翻译模型？」、
  体积（约 1.1GB）、来源、隐私声明（翻译在本机完成，内容不会上传）、下载/取消按钮。
  取消 → 走失败路径（按钮恢复、内容保留，可稍后重试）；完成 → **自动重试翻译一次**
  （同 iOS 语义），本次翻译成功后弹窗不再出现。
- 模型已存在且校验通过时零网络请求（验收「无云端翻译请求」的硬保证：运行时
  仅加载本地 GGUF，代码路径上不存在把输入文本发往网络的可能）。

### 2.3 引擎封装 `Translate::LocalEngine`（新文件 `translate/local_engine_llama.{h,cpp}`，平台无关；Windows 接线在 `platform/win/`）

- 专用 worker `QThread`：加载 GGUF、建立 `llama_context`、推理全部在 worker；
  主线程零阻塞。模型惰性加载（首次翻译或下载完成时），空闲超时（如 5 分钟）
  后卸载释放约 1.5GB 内存。
- `translate(QString zh, done)`：入队 → worker 推理（贪心解码、限最大输出 token、
  设 abort 回调）→ `crl::on_main` 回调结果（回调模式照抄
  `platform/mac/translate_provider_mac.mm` L51-85 的 weak_ptr + `crl::on_main` 惯例）。
  Prompt 用官方对话模板，指令固定「把以下中文翻译成英文，只输出译文」。
- `reset()`：`generation++` 丢弃全部在队任务；通过 abort 回调**真正中断**进行中的
  生成（llama.cpp 支持，优于 CTranslate2 的只能等待）；必要时在 worker 上销毁
  重建 context —— 对齐 iOS `reset()` 语义，僵尸请求无法堵死队列。

### 2.4 平台提供者接线（`platform/win/translate_provider_win.cpp` 新增）

把现内联 stub 从 `translate_provider_win.h` 移出，实现：

- `Platform::IsTranslateProviderAvailable()` → 模型已下载且校验通过（**不做**隐式下载触发）。
- `Platform::CreateTranslateProvider()` → 返回包装 `LocalEngine` 的
  `Ui::TranslateProvider`（`supportsMessageId() == false`，接口签名照
  `translate_mtproto_provider.cpp` L26-43）。副作用（正向收益）：设置开启
  `usePlatformTranslation` 且模型已存在时，消息翻译条在 Windows 也变为离线；
  模型不存在时保持现行云端回落，不强依赖 A文 的下载流程。

**A文 服务不经过 `Ui::CreateTranslateProvider(session)` 工厂**（该工厂可能回落
云端），直接持有本地引擎；引擎/模型不可用时触发 §2.2 下载流程。云端路径在
A文 流程中物理不存在。

## 3. UI 设计

### 3.1 按钮控件（新文件 `history/view/controls/history_view_compose_translate_send_button.{h,cpp}`）

仿 `ComposeAiButton`（同目录 179 行参考实现）：`Ui::RippleButton` 子类，
`shownValue()` 驱动 `Animations::Simple` 自绘缩放+淡入（约 180ms，opacity 0→1、
scale 0.6→1）；`prepareRippleMask` 用圆形胶囊。新增状态：

| 状态 | 表现 |
|---|---|
| Normal | 强调色胶囊（与发送按钮同色，取发送按钮同款底色 style）+ 白色「A文」图标（28×18 画布） |
| Busy（翻译中） | α≈0.4、`setDisabled(true)`，防连点（点击回调里同时有 `_inFlight` guard） |
| Failure | 1 秒恢复 + 水平抖动动画（±4px 衰减）+ toast 错误 |

图标与样式：在 `historyAiComposeButton` 所在 `.style` 文件旁新增
`historyTranslateSendButton`（IconButton）与 `historyTranslateSendSkip`（=6px）；
「A文」矢量图标按仓库 icon codegen 流程加入 `Telegram/Resources`。尺寸与发送
按钮同高（`st::historySendSize.height`）。

### 3.2 布局（同容器、字段避让）

`updateControlsGeometry()`（L5472 起）两处改动：

1. **字段避让宽度**（fieldWidth 公式 L5481-5512，iOS §4.1 的桌面等价物）：
   追加 `- (translateSendShown ? (st::historyTranslateSendSkip + _translateSend->width()) : 0)`。
2. **右侧栈**（L5575-5576 之后、`_editStars` 之前）：

```cpp
if (!_translateSend->isHidden()) {
    _translateSend->moveToRight(right + st::historyTranslateSendSkip, buttonsTop);
    right += _translateSend->width() + st::historyTranslateSendSkip;
}
```

### 3.3 显隐条件（`updateTranslateSendVisibility()`）

```cpp
const auto shown = _wrap->isVisible()
    && _field->isVisible()                 // bot 键盘接管时隐藏
    && HasSendText(_field)                 // 有文字（仓库现成 helper，L1319 用法）
    && !_recording.current()               // 语音录制中（rpl::variable<bool>，.h L700）
    && !_replaceMedia                      // 媒体替换/编辑态
    && (!_sendAsFile || _sendAsFile->isHidden()) // 附件发送流程
    && !textExceedsMaxSize()
    && computeSendButtonType() == Ui::SendButton::Type::Send;
    // ↑ 同时排除：编辑消息(Save)、inline bot(Cancel)、录音(Round/Record)
```

调用点：`updateSendButtonType()` 末尾（L5397-5458，所有文字/录音/编辑状态变化
都已经汇聚到此处，天然与发送按钮动画同帧触发）+ `updateControlsVisibility()`
（L5646，与 `updateAiButtonVisibility()` L5693 并列）。显隐翻转即
`_translateSend->setVisible(shown)`，动画由按钮自身 `shownValue` 驱动。

## 4. 点击流程（状态机，逐条映射规格 §3）

入口 `ComposeControls::translateSendButtonPressed()`：

| 步 | 动作 | 落点 |
|---|---|---|
| 0 | IME 组合态提交：`QGuiApplication::inputMethod()->commit()`（commit 同步上屏，验收用例覆盖） | 先例 `ton_common.cpp:381` |
| 1 | 读原文：`_field->getTextWithAppliedMarkdown().text`（同步）；trim 后为空 → 忽略 | |
| 2 | emoji 摘出：按码点扫描 `Ui::Emoji::Find(ch, end, &len)`，摘出全部 emoji 序列；剩余纯文字 trim。纯文字为空（纯 emoji）→ 直接发送原文（不翻译） | `fireTranslateSend()`（见下） |
| 3 | 语言判定：纯文字含 CJK 汉字（U+3400–9FFF、U+F900–FAFF）→ 强制 zh；否则 `Platform::Language::Recognize`，结果为 en / 未知 / **非中文的任何语言** → 直接发送原文（第一版单向 zh→en，不做无意义翻译） | |
| 4 | 模型就绪检查：未下载 → 确认弹窗 → 下载中显示进度（按钮保持 Busy，α0.4）→ 完成（或取消/失败）。已就绪 → `Translate::SendService::translate(text)`，15s 超时；期间按钮 Busy | §2.2、§5 |
| 5 | 翻译完成：先校验 `_field->getTextWithTags() == _original`（用户若已改动文字则丢弃结果、恢复按钮——先例 `ComposeAiRewrite::applyResult` L262-303 的竞态守卫） | |
| 6 | 成功：译文 = 纯文字译文 + (`" "` + emoji 空格连接，仅当有 emoji)；`setFieldText({译文, {}}, TextUpdateEvent::SaveDraft, HistoryAction::NewEntry)` **同步**替换 → 立即 `fireTranslateSend()` | `setFieldText` L2674 |
| 7 | 失败（引擎错误/超时/下载取消）：`service.reset()` → 按钮恢复+抖动+toast；**输入框内容原样保留**，可重试 | §5 |

**`fireTranslateSend()` —— 与发送按钮完全相同的路径**（本设计的核心接线）：

在 `sendContentRequests()` 的 `rpl::merge`（L2245-2252）中并入第四路事件流：

```cpp
// 成员：rpl::event_stream<Api::SendOptions> _translateSendRequests;
return rpl::merge(
    _send->clicks() | ...,
    _fieldSubmits.events() | ...,
    _sendCustomRequests.events() | cancel | custom,
    _translateSendRequests.events() | cancel | custom);   // ← 新增
```

`cancel` 过滤器复用现有语义（发送前先取消活动中的 AI 改写，`_aiRewrite->cancelActive()`）。
事件沿 `sendRequests()`（付费星星校验 L2268-2288）→ `ChatWidget::send(options)`
（消费者 L1717-1720）→ `sendTextWithTags()`（慢速模式/限制/付费确认全在
`GetErrorForSending`）→ 成功后 `_composeControls->clear()`（L2826-2829）。
**不自行组装任何消息入队**；译文替换后发送链读取的是输入框实时内容（同步生效，
无 iOS §4.5 所述竞态）。

各路径对照：

| 场景 | 是否 setFieldText | 发送 |
|---|---|---|
| 纯 emoji / 纯英文 / 非中文 | 否（输入框不动） | `fireTranslateSend()` |
| 翻译成功 | 是（同步替换） | `fireTranslateSend()` |
| 翻译失败 / 下载取消 | 否（内容保留） | 不发送 |

慢速模式：发送按钮此时被禁用，A文 仍可见；点击后与「发送按钮可用时按下」同路径，
由下游 `GetErrorForSending` 弹慢速模式 toast，输入框保留译文（与 iOS
`sendButtonPressed` 的拦截行为同语义）。

## 5. 稳定性机制（规格 §4.4 全量落实）

新增 `Translate::SendService`（`Telegram/SourceFiles/translate/translate_send_service.{h,cpp}`，平台无关）：

1. **单 in-flight**：同一时刻只允许一个请求；进行中再点无效（UI 层 `_inFlight` + 按钮禁用双保险）。
2. **15s 超时**：`base::timer` 计时；到点即按失败处理（worker 上的推理经 abort 回调
   中止，结果因 generation 过期被丢弃），按钮立即恢复可重试。
3. **`reset()` 解堵**：超时/失败时调用 —— `generation++` 作废在队任务；abort 回调
   中断挂死生成；必要时 worker 上重建 context（llama.cpp 的 abort 能力使
   「invalidate 活动会话」真正成立）。后续请求**立即**可用（验收 §9 用例 8 专门验证）。
4. **重试一次**：两类场景保留 iOS 语义——
   - 模型下载完成 → 自动重试翻译一次；
   - 引擎加载失败（文件损坏等）→ 提示 + 自动重试一次；仍失败才报错。
5. **竞态守卫**：翻译完成时输入框内容若已变化（用户继续打字/清空），丢弃结果、
   恢复按钮、不替换不发送。

## 6. 文件清单

### 新增

| 文件 | 内容 |
|---|---|
| `Telegram/SourceFiles/history/view/controls/history_view_compose_translate_send_button.{h,cpp}` | 按钮控件（胶囊/A文 图标/显隐动画/Busy/抖动） |
| `Telegram/SourceFiles/translate/translate_send_service.{h,cpp}` | 翻译发送服务：emoji 摘接、CJK 判定、单 in-flight、15s 超时、generation/reset、worker→main 回调 marshal、32KB 错误日志（M2 ✅） |
| `Telegram/SourceFiles/translate/local_engine.{h,cpp}` | 引擎核心（M1 冒烟核心原样收编，Qt-free）：worker 线程、惰性加载/卸载、abort 真实中断、prompt 模板、调试超时钩子 `TELEGRAM_TRANSLATE_SEND_TEST_TIMEOUT`（M2 ✅） |
| `Telegram/SourceFiles/translate/model_downloader.{h,cpp}` | 模型多源下载（断点续传/进度/取消）+ sha256 校验 + manifest 常量内置于实现（M2 ✅） |
| `Telegram/SourceFiles/platform/win/translate_provider_win.cpp` | 平台提供者真实现（stub 从 .h 移出）；消息翻译条复用本地引擎（M3 ✅） |
| `Telegram/Resources/.../translate_manifest.json` | ~~模型清单文件~~ 已改为常量内置于 `model_downloader.cpp`（版本/sha256/尺寸/下载源），无需资源文件 |

### 修改

| 文件 | 改动 |
|---|---|
| `history_view_compose_controls.cpp/.h` | 成员 `_translateSend`、`_translateSendRequests`；创建（L1263 `_aiButton` 旁）；`sendContentRequests()` merge 第四路（L2245-2252）；`updateControlsGeometry()` fieldWidth + 右侧栈（L5481-5512、L5575）；`updateSendButtonType()` 末尾与 `updateControlsVisibility()` 挂 `updateTranslateSendVisibility()`；`translateSendButtonPressed()` 流程 |
| `platform/win/translate_provider_win.h` | 移除内联 stub，改为声明（M3 ✅） |
| `Telegram/CMakeLists.txt` | 登记 6 个新源文件（translate/ 进主列表按后缀平台过滤；`translate_provider_win.cpp` 进 platform/win 块）+ `include(cmake/lib_llama.cmake)` + 链接 `desktop-app::lib_llama`（M3 ✅） |
| `Telegram/cmake/lib_llama.cmake` | 新增：add_subdirectory(ThirdParty/llama.cpp) + 别名 + 链接 Telegram；源码位置 `Telegram/ThirdParty/llama.cpp`（本机为指向 `m1-engine/llama.cpp` 的符号链接，构建机需克隆/复制 llama.cpp 到该路径）（M3 ✅） |
| `.style` 文件（与 `historyAiComposeButton` 同文件） | `historyTranslateSendButton`、`historyTranslateSendSkip`、A文 图标 |
| lang 键 | tooltip/下载弹窗/错误文案（`lng_translate_send_*`），走 `lang.strings` 常规流程 |

编码约定：新文件带仓库标准版权头、Tab 缩进、`rpl::`/`Fn<>`/`base::` 风格与
周围代码一致（见 `ComposeAiButton`/`ComposeAiRewrite`）。

## 7. 构建与体积

- llama.cpp 静态库（CPU，无 CUDA）：二进制约 +2–5MB，MSVC ≥ v143，C++20。
- **集成事实（M1 在 llama.cpp master 核实）**：当前 master 已改用
  `llama_batch_ext_*` / `llama_process()` 新接口（不再有 `llama_decode` 旧签名），
  统一 CLI 目标名为 `llama`（即 libllama 静态库）；ggml-cpu 依赖 **OpenMP**
  （Linux 链接需 `-fopenmp`，MSVC 需开 /openmp）。以 `m1-engine/README.md`
  记录的接口为准。
- **安装包不变大**（模型走首次下载）；下载包 Q4_K_M 约 1.1GB，断点续传防中断浪费。
- 磁盘缓存：`tdata/translatemodels/` 约 1.1GB + 加载期内存约 1.5GB（空闲自动卸载）。
- CI/本地构建不变：`configure.bat` + CMake 流程照旧；manifest（sha256）由构建脚本
  从指定 GGUF 产出物生成。

## 8. 日志（规格 §4.7）

- 成功路径**零日志**（不写 `Logs::`，不写 qInfo）。
- 失败写一行到 `tdata/translate_send_errors.log`：时间 + 错误类别 + 上下文长度。
  文件 32KB 硬上限，超限清空重写。系统日志仅保留 error 级。

## 9. 验收用例映射（规格 §7 全过才算完成）

| # | 输入/操作 | 预期 | 桌面端操作 |
|---|---|---|---|
| 1 | 纯中文 | 译文英文自动发出 | 输入中文 → 点 A文 |
| 2 | 中文+表情（开头/结尾/中间各测） | 英文发出且 emoji 全部保留（追加末尾，空格分隔） | 同上三组 |
| 3 | 语音录制中直接点 A文 | 按钮不可见（录音态隐藏）→ 行为等价 iOS 用例（无损坏） | 按住录音 → 观察 A文 隐藏；停止后恢复 |
| 4 | 拼音组合态未上屏直接点 A文 | 组合态先提交，正常翻译发出；输入法状态正常，后续可继续输入中文 | 微软拼音/搜狗输入一半 → 点 A文 → 继续打字验证 IME 未损坏 |
| 5 | 纯英文 | 原样直接发出，不翻译 | — |
| 6 | 纯 emoji | 原样直接发出，不翻译 | — |
| 7 | 模型缺失（首次点击） | 弹下载确认；装完**自动**完成本次翻译发送；取消下载则恢复按钮、内容保留，稍后可重试 | 全新环境首次点击；断网/中途取消各测一轮 |
| 8 | 制造一次超时后紧接一条普通中文 | **立即**正常翻译（队列未被僵尸堵死） | 调试开关 `TELEGRAM_TRANSLATE_SEND_TEST_TIMEOUT=1` 注入 >15s 延迟一次，随后关闭 |
| 9 | 连续快速多次点击 | 不连发（`_inFlight` guard）、不变砖 | — |
| 10 | 全程抓包 | 翻译请求零外发（仅首次模型下载走配置的源） | 用例 1/2 执行期间网络抓包验证 |

新增桌面专属验收：暗色/亮色主题下按钮底色与发送按钮一致；右侧按钮全展开
（silent+schedule+ttl 等）时字段避让正确不重叠；DPI 缩放 100%/150%/200% 布局正常。

## 10. 已接受的限制（不顺手修复，规格 §8）

- emoji 统一追加译文末尾，不保原文位置。
- 译文为纯文本：链接/提及/加粗等格式丢失（发送走 `TextWithTags{译文, {}}`）。
- zh → en 单向（功能名即「翻译并英文发送」）；日文中的汉字会被判为 zh
  （与 iOS 同语义，保持一致）。
- 慢速模式/付费消息提示出现在「翻译之后」（先翻译再由发送路径拦截），输入框
  此时为译文 —— 与 iOS 行为相同。
- Windows 无触觉反馈：错误反馈 = 抖动 + toast（+ 提示音）。
- 首次使用需下载约 1.1GB 模型（用户已确认接受）。

## 11. 风险与对策

| 风险 | 对策 |
|---|---|
| Hy-MT3-1.8B 质量不达预期 | ~~M1 冒烟已通过~~：20 句中文聊天测试集 20/20 通过，p95 629ms，口语/俚语/技术词/成语全部正确（`m1-engine/README.md`）；后续可扩测试集，接口已隔离引擎，备选：OPUS-MT（小）或 Hy-MT3-7B（大）整体换装 |
| llama.cpp MSVC 静态编译与链接 | libraries 配方独立验证；CPU 后端无 CUDA 依赖，编译失败风险低 |
| 模型下载源可达性（HF 在部分地区不可达） | 多源列表（GitHub Releases 优先），逐源回退 + 断点续传 |
| 个别 IME 上 commit 时序异常 | 验收用例 4 覆盖微软拼音/搜狗/QQ 拼音；必要时 commit 后读回对比，未上屏则按失败路径恢复 |
| 推理挂死/内存问题 | 15s 超时 + abort 回调真实中断 + 会话重建；崩溃域隔离可选后续改独立子进程（当前不做） |
| 1.8B 生成幻觉（改写/漏译） | 贪心解码 + 固定指令「只输出译文」+ 最大 token 限制；测试集评审把关 |

## 12. 建议实施顺序

1. **M1 引擎 ✅**（2026-12-19）：llama.cpp 静态库 + 引擎核心 + 官方 GGUF 冒烟全过
   （20/20 句，p95 629ms；结果与产物见 `m1-engine/README.md`）。
2. **M2 服务 ✅**（2026-12-19）：`Translate::SendService`（emoji/判定/超时/abort/reset）
   + `ModelDownloader`（多源下载/校验/断点续传）+ 32KB 错误日志；引擎语义独立验证
   （m1-engine `test_cancel` 6/6 PASS：取消即时中止、取消后立即可用、reset 覆盖
   运行+排队、超时钩子注入正常）。
3. **M3 接线 ✅**（2026-12-19，待完整应用构建做编译验证）：`translate_provider_win.cpp`
   （消息翻译条离线化 + 语言名映射）+ `Telegram/cmake/lib_llama.cmake`（正式版，
   自动平台过滤：`_win` 后缀文件仅 Windows 编译）+ 新文件登记 + ComposeControls
   服务注入（隐藏快捷键 **Ctrl+Alt+T** 触发端到端：确认下载→翻译→同步替换→
   标准发送链；下载确认弹窗 + 25% 步进 toast 进度为 M3 临时实现，M4 换正式 UI）。
4. **M4 UI ✅**（2026-12-19）：A文 按钮落地（`history_view_compose_translate_button.{h,cpp}`
   + `chat_helpers.style` 条目 `historyTranslateSendButton`/`historyTranslateSendSkip`，
   纯绘制 A文 文字无需图标资源；布局避让/右栈插入/显隐动画/禁点变暗/失败抖动全部实现）
   + **配置菜单**（按钮右键：启用/停用开关 + 源语言/目标语言子菜单，语言列表来自
   Hy-MT3 能力表 36 语种 `translate/translate_languages.h`，勾选态记忆）+
   **设置持久化**（`core_settings`: `translateSendEnabled` 默认开 /
   `translateSendFrom` 空=自动检测 / `translateSendTo` 默认 en；序列化尾部追加，
   旧数据兼容）+ **正式文案**（15 个 `lng_translate_send_*` lang keys，中文为
   fork 基础值——云语言包不含这些自定义键，回退即中文）+ **下载进度正式弹窗**
   （进度条 + 百分比 + 取消按钮，关闭即取消下载，完成自动重试）。
5. **M5 打磨**：Busy/抖动/toast、调试开关、验收用例全过。
