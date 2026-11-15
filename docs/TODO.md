# TODO / 鏈畬鎴愪簨椤癸紙2026-11-14 鏀跺伐蹇収锛?

> 鏈枃浠惰褰?*宸茶惤鍦?*涓?*鏈畬鎴?杩涜涓?*鐨勫伐浣滐紝閬垮厤涓嬫鎺ユ墜閲嶆柊鑰冨彜銆?
> 鍩虹嚎锛歚main` = `ee768fd`锛堝惈妯″潡鎺ュ彛鍘熷瀷 `modules/fusion.ui.ixx`锛夛紱WIP 鍒嗘敮宸叉竻绌恒€?
> 褰掓。锛氭湰杞娓呯悊鐨勪复鏃舵帰閽?涓€娆℃€ц剼鏈凡绉诲埌 `artifacts/_wip_2026-11-14/`锛堣 gitignore锛屽彧鍦ㄦ湰鏈猴級銆?

## 0.1 2026-11-15 宸ュ叿閾惧崌绾э紙閲嶈锛?

- 鐢ㄦ埛宸插崌绾?**MSVC 19.52.37029**锛坱oolset 14.52锛変笌 **CMake 4.5.0**锛?*妯″潡鍐?lambda 鐨?C2440 宸茶宸ュ叿閾句慨澶?*锛堢敤鎴峰凡瀹炴祴锛夈€?
- 鍥犳 **銆宭ambda 鈫?鍛藉悕 functor銆嶆敼閫犲叏閮ㄤ綔搴?*锛屼笉閲囩敤锛沗widgets.hpp` / `theme_service.hpp` **淇濇寔鍘?lambda 鍐欐硶锛堝熀搴曚笉鍔級**銆?
- 浣滃簾鐨勬敼閫犲垎鏀?`wip/modules-lambda` 宸插垹闄わ紙鏈湴 + 杩滅锛夛紝鍏朵腑鍞竴淇濈暀鐗╂槸 `modules/fusion.ui.ixx` 鍘熷瀷锛堝凡鏀惰繘 main锛夈€?
- 涓嬩竴姝ヤ笉鏄敼鍐欐硶锛岃€屾槸**鐢ㄦ柊宸ュ叿閾剧洿鎺ラ獙璇?40/40**锛屽啀鎸?搂1.3 鎺ヨ繘 CMake銆?
- **宸ョ▼宸叉妸 `cmake_minimum_required` 鎻愬埌 4.5**锛坄CMakeLists.txt`锛宲resets 鍚屾 `4.5.0`锛夛細鏃?`build/` 缂撳瓨鏄?CMake 3.x 鐢熸垚鐨勶紝**棣栨蹇呴』閲嶉厤**锛坄cmake -S . -B build -G "Visual Studio 18 2026"` 鎴栧垹 `build/CMakeCache.txt`+`CMakeFiles`锛夛紱鏂伴厤涓€娆″疄娴?**18.3 s**锛屽苟鑷姩閫変腑 toolset `14.52.37025`锛坈l 19.52.37029锛夈€?

## 0. 褰撳墠鑳藉姏涓庢瀯寤虹幇鐘?

| 椤?| 鐘舵€?|
|---|---|
| 榛樿鏋勫缓 | **鏁村簱 C++20 妯″潡**锛坄fusion_ui_module` + `FILE_SET CXX_MODULES`锛夛紝Release 骞插噣鍏ㄩ噺 **107.0 s = 1.78 min**锛? error锛?9 exe |
| 鏋勫缓鍛戒护 | `.\build.ps1 -Config Release -Clean`锛屾垨 `cmake --build --preset release --clean-first` |
| 涓茶鍘熸牱 | 560.1 s锛堝鐓э級 |
| 鍗?TU | plain 14.03鈫?.58 s锛泃ree_view 20.45鈫?0.60 s锛沢allery 29.31鈫?5.91 s |
| Modules | **鏈帴涓诲伐绋?*锛涙渶灏忓伐绋嬪凡璇佹槑銆孷S 鐢熸垚鍣?+ CMake `CXX_MODULES` + 涓€鏉?`cmake --build build --config Release`銆嶅彲琛?|
| 宸茬煡澶辫触 | `ui_scrollbar_controls_test --auto` 鐨?`R36: lane redrew during hover (laneDraws=0)`锛坄c8d42b7` 閬楃暀锛?|

## 1. 杩涜涓細鏁村簱妯″潡鍖栵紙C++20 modules锛?

**鐩爣**锛歚cmake --build build --config Release` 涓€鏉″懡浠よ蛋妯″潡鏋勫缓骞朵骇鍑?`build\Release\*.exe`锛涢璁″共鍑€鍏ㄩ噺 **50鈥?0 s**銆?

**宸插畬鎴?*
- 鍘熷瀷锛?06 涓」鐩ご + 53 涓?std 澶寸紪鎴愬崟涓?`export module fusion.ui`锛坄modules/fusion.ui.ixx`锛屽湪 `wip/modules-lambda` 鍒嗘敮锛夛紱VS 鐢熸垚鍣ㄥ師鐢?`cl /interface` 璺緞璺戦€氾紱40 涓?TU 閲?**33/40** 鍙?`import`銆?
- 銆屼竴鏉″懡浠ゃ€嶉獙璇侊紙scratch锛屾湭杩涗粨锛夛細`add_library` + `FILE_SET CXX_MODULES` 鈫?`cmake --build build --config Release` 鍗冲彲锛屾櫘閫?PowerShell锛屾棤闇€ vcvars/Ninja/鑴氭湰锛涗骇鐗╄惤 `build\Release`銆?
- lambda 鎵?1锛?*宸蹭綔搴?*锛夛細鏃╂湡鍦?MSVC 14.51 涓婃妸 `widgets.hpp` 19 澶?+ `theme_service.hpp` 2 澶勬敼鎴愮被鍐?functor锛涢殢宸ュ叿閾惧崌绾?*鍏ㄩ儴鍥為€€**锛屼笉閲囩敤锛堣 搂0.1锛夈€?

**鏈畬鎴愶紙鎸夐『搴忥級**
1. **鏂板伐鍏烽摼楠岃瘉 40/40**锛氱敤 MSVC 19.52.37029 + CMake 4.5 鐩存帴缂?`modules/fusion.ui.ixx`锛岀‘璁?40 涓?TU 鍏ㄩ儴 `import fusion.ui;` 閫氳繃锛?*淇濇寔鍘?lambda 鍐欐硶**锛屼笉鏀逛换浣?facade 鍐呴儴瀹炵幇锛夈€?
2. ~~lambda 鎵?2~~ **鍙栨秷**锛堜笉鍐嶉渶瑕佹敼鍐欐硶锛夈€?
3. **涓诲伐绋嬫帴鍏?*锛堢害 3 琛屽紡锛夛細
   ```cmake
   add_library(fusion_ui_module STATIC)
   target_link_libraries(fusion_ui_module PUBLIC fusion_ui)
   target_sources(fusion_ui_module PUBLIC FILE_SET CXX_MODULES FILES modules/fusion.ui.ixx)
   # 39 涓?exe锛歭ink fusion_ui_module锛屾簮鐮佹敼涓?import fusion.ui;
   ```
   R10 璺緞涓嶅彉锛堜骇鐗╀粛鍦?`build\Release`锛夈€?
4. **閫€褰?PCH**锛氭ā鍧楀紑鍚椂 PCH 蹇呴』鍏筹紙PCH 寮哄埗鍖呭惈 std 澶?鈫?娣风敤 C2572锛夛紱鐢?`FUSION_MODULES` 閫夐」闂ㄦ帶锛?*榛樿浠嶆槸 PCH**锛岀洿鍒?40/40 + 鍥炲綊鍏ㄧ豢鎵嶅垏榛樿銆?
5. **`import std;`**锛氬綋鍓嶅伐鍏烽摼**涓嶅彲琛?*锛圕Make VS 鐢熸垚鍣ㄤ笉鏀寔 + MSVC 14.51 绂佹 std 澶翠笌 std 妯″潡娣风敤锛屽疄娴?C2011/C2953/C2995/C2374锛夈€備笉瑕侀噸澶嶅皾璇曪紝闄ら潪鎹?Clang-cl 鎴?MSVC 鏀惧紑闄愬埗銆?
6. 鏀跺熬锛氭洿鏂?`docs/BUILD_PERF.md` 涓?`docs/BUILD_PERF_MODULES.md` 鐨勬渶缁堟暟瀛楋紱鎶娿€屼竴鏉″懡浠ゃ€嶅啓杩涙枃妗ｉ椤点€?

## 2. 宸茬煡缂洪櫡 / 寰呬慨锛堥潪鏈疆寮曞叆鎴栨湰杞粫杩囷級

1. **`ScrollBarLane` 灞傚潗鏍囩郴 0.5脳 鍋忕Щ**锛圖PI 192锛夛細鏉＄粡 `SetHostBounds鈫扴etBounds鈫扗Comp visual offset` 鍚庣敾鍒版湡鏈涗綅缃殑涓€鍗娿€俤emo 宸叉敼涓恒€屼袱鏍忔樉寮忚蛋鍐呭灞傘€嶏紙`SetScrollBarLaneAutoAttach(false)`锛夛紝瑙嗚涓庡熀绾块€愬儚绱犱竴鑷达紱**lane 鏈粯璁ゅ惎鐢?*锛圧36 鍙 `ui_scrollbar_controls_test` 鐢ㄥ埌锛夈€?
   寰呬慨锛歚include/ui/core/canvas_layer.hpp` 灞傚師鐐?DPI 鎹㈢畻 + `Container::SyncScrollBarLane` 璋冪敤閾撅紝淇ソ鍚庨噸寮€鑷姩鎺ョ骞惰窇 `scrollbar_layer.txt`銆?
2. **`ui_scrollbar_controls_test` R36 妫€鏌ュけ璐?*锛坄laneDraws=0`锛宍c8d42b7` 寮曞叆锛夛細涓庝笂涓€鏉″悓婧愶紝闇€涓€璧蜂慨銆?
3. **妯粴鐨?lane 鏈帴鍏?*锛歚scrollbar_horizontal.txt` 閲?`laneCreated=0 laneDraw=0 lane=off(P0-coord)`锛涙í婊氭湰韬紙`RowLayout` 鎸?`scrollX` 鍋忕Щ銆乣contentWidth_`銆乣NeedsHorizontalScrollBar`锛夊凡鍙敤銆?
4. **鐪熷疄鍙岀獥鍙ｈ骞冲彴鍗曚緥鎸′綇**锛歚platform/ui_window.hpp:350` 杩涚▼绾?`WindowState` + `UiWindowLoop::Instance()`锛岀浜屼釜 App 瀹炴祴 `0xC0000409`銆俁31 鏈繃锛沗multi_app.txt` 鍙獙璇佷簡銆屼袱涓?runtime + 涓や釜 UIAnimationSystem銆嶇殑鍔ㄧ敾鍒嗗尯銆?
   寰呬慨锛歱latform 鍗曚緥鎸?App 鍒嗗尯鎴栨敼澶氬疄渚嬶紙杈冨ぇ锛夈€?
5. **R1 鎬ц兘鏁板瓧闄堟棫**锛氭灦鏋勯噸鏋勶紙瑁佸壀閾?LayoutPolicy/鍗＄墖鍒犻櫎锛夊悗鏈噸娴嬩笁鎬侊紙闈欐/婊氬姩/鍒囬〉锛夛紝鍙湁鏃у熀绾裤€?
6. **Debug 鍏ㄩ噺鏋勫缓鏈噸璺?*锛堟湰杞彧澧為噺缂栬繃 Debug 鐨?hello/gallery锛夈€?
7. **`split_accept.txt` 鏇惧嚭鐜?`pass=0`**锛堟湰鍦拌繍琛屼骇鐗╋紝鏈綊鍥狅級锛氶渶鍦ㄥ共鍑€ HEAD 涓婇噸璺戝苟纭鏄幆澧冭繕鏄洖褰掋€?

## 3. 宸蹭氦浠橈紙鍕块噸澶嶅仛锛?

- 瀹夸富绾紩鎿庡寲锛氬崱鐗?鍙屾爮/`leftCard_/rightCard_/ArrangeCard/TryApplyFastSizeLayout/SetCardSurfaces/...` **鍏ㄤ粨 0 鍛戒腑**锛沗host.hpp` 3389鈫拁2984 琛屻€?
- 瑁佸壀閾撅細`ClipViewport` + 缁勪欢鍐呰仈閾撅紙鈮?锛? 娈?key 鍚摼/婊氬姩/浠ｆ暟锛沗componentClipOwners_` 宸插垹銆?
- 甯冨眬锛歚Container` + `LayoutPolicy`锛圕olumn/Row/Scroll/Overlay锛? `Overflow`/`scrollOffsetX/Y`銆?
- 妯粴鑳藉姏锛坄RowLayout` scrollX + 閫傞厤鍣紝`ScrollableContent` 鎺ュ彛鏈敼锛夈€?
- 鍔ㄧ敾鍒嗗尯锛氭瘡 `UiHost` 涓€涓?`AnimationRuntime`锛宍Bind` 涓嶅啀娓呭叏灞€锛坄ui::animate_for` 浼樺厛瀹夸富 runtime锛夈€?
- 鏋勫缓鎻愰€燂細闃舵 1锛坧resets/骞惰/鍘?860 澶达級+ 闃舵 2锛堝叡浜?PCH锛孋L 鈭?2%銆佸閽?鈭?6%锛夈€?
- demo 瑙嗚锛歚fb8d167`/`652dbfd` 涓庡熀绾匡紙`98670b6`銆乼ag `compared-base-before-migrate`锛夐€愬尯鍩?diff=0锛沜aption 甯?title/hover 涓庡熀绾垮ⅷ杩?楂樹寒 bbox 涓€鑷淬€?

## 4. 鎺ユ墜绗竴姝ュ缓璁?

1. 鍦?`main` 涓婄洿鎺ヨ窇妯″潡璺緞锛氱敤 **MSVC 19.52.37029 + CMake 4.5** 缂?`modules/fusion.ui.ixx`锛岀‘璁?40/40 TU 鍙?`import fusion.ui;`锛?*鍩哄簳鍐欐硶涓嶅姩**锛屼笉瑕佸啀鏀?lambda锛夈€?
2. 40/40 缁垮悗鎸?搂1.3 鎺ヤ富宸ョ▼锛坄FILE_SET CXX_MODULES`锛屼竴鏉?`cmake --build build --config Release`锛夈€?
3. 骞惰鎺ㄨ繘 搂2.1/搂2.2锛坙ane 鍧愭爣绯伙級锛岃繖涓€鏉″悓鏃朵慨鎺?R36 鐨勫凡鐭ュけ璐ャ€?
4. 姣忔鏀瑰姩鍚庤嚦灏戣窇锛歊elease 骞插噣鍏ㄩ噺锛堚墹3 min 鍙帴鍙楋級銆乣ui_gallery --auto`銆乨emo/hello 璧峰仠銆?


## 5. 2026-11-15 宸茶惤鍦帮細鏁村簱妯″潡鍖栵紙PCH 閫€褰癸級

* **涓€鏉″懡浠?*锛歚cmake -S . -B build -G "Visual Studio 18 2026"` 鈫?`cmake --build build --config Release`锛?
  涓嶉渶瑕?`build.ps1`/preset/vcvars锛屼骇鐗╁湪 `build\Release\*.exe`銆?
* **鏁板瓧**锛氬共鍑€鍏ㄩ噺 **107.0 s / 0 error / 39 exe**锛沗fusion.ui.ifc` 35.9 MiB锛涙ā鍧楁帴鍙?`cl /interface` 32.4 s锛?
  40/40 TU 鍏ㄩ儴 `import fusion.ui;`銆?
* **PCH 宸插垹骞插噣**锛歚fusion_pch`銆乣target_precompile_headers`銆乣cmake/ui_pch.hpp`銆乣cmake/pch_stub.cpp`銆?
  `FUSION_PCH` 鍏ㄩ儴绉婚櫎锛坄git ls-files cmake` 鍙墿 `gen_version.cmake`锛夈€?
* **lambda 鍘熸牱淇濈暀**锛堝伐鍏烽摼 19.52 宸蹭慨 C2440锛屼笉鍋?functor 鏀归€狅級銆?
* **`__tlregdtor` 鍧?*锛歱opup 闃村奖鐨?`thread_local` 瀹氫箟鎼繘妯″潡瀹炵幇鍗曞厓 `modules/fusion.ui.impl.cpp`
  锛坄ThreadLocalPopupShadow()`锛夛紝璇箟涓嶅彉銆?
* **鍥炲綊**锛歡allery --auto pass=1锛沠usion_window/ui_hello 鍏崇獥 9 ms锛汻1 peak 2.22鈥?.34 ms銆乷ver=0銆?
* **涓嬩竴姝ワ紙鎬ц兘锛岄潪闃诲锛?*锛?07 s 鈫?鐩爣 50鈥?0 s銆傚ぇ澶存槸妯″潡涓茶鍓嶇疆锛?5鈥?9 s锛? 娑堣垂绔ā鍧楁壂鎻?
  锛?69 s 鍚堣锛? Link锛?06 s 鍚堣锛夈€傝瑙?`docs/BUILD_PERF.md` 搂9.5銆?

## 2026-11-15 .cppm 一次性迁移（迁移期导出例外）

- 迁移期（全部 .cppm 落地并通过验收之前）**允许全导出**：include/fusion/** 中除 detail/ 外，测试与 demo 实际使用的符号可临时 export；
  ui/detail/test_mode.* 走独立模块 usion.testing（不导出到产品程序）。
- 迁移完成后 3 个工作日内必须收口：生成 include/fusion/public-api.txt（+ public-api.testing.txt），按清单删掉多余 export，并回填 R56 的 source_purity.txt。
- 原因：public-api.txt 初稿尚不存在，而 components/、core/ 的公开面被 20+ 个测试直接使用；先迁移再收口，避免一边迁移一边维护清单造成两次返工。

## TODO-2026-11-15 — 真·逐文件模块（"改一个头只重编一个文件"）

**状态**：未做，等用户发话。

**目标**：把 `fusion:core` 那 111 个头的聚合分区拆成"每个头一个模块单元"，
让改一个框架头只重编它自己 + 直接依赖它的 TU，而不是像现在这样重编整份 `:core`
（实测：改 1 个头 = 全链路 229.8 s；干净全量 149.6 s）。

**历史阻塞（必须先在代码里解决，不是构建参数能绕的）**：

1. **ifc 体量爆炸**：112 个 per-file 分区实测产生 **94 个 ifc / 1.31 GB**，
   单个最大 52.7 MB，全量构建 **>20 分钟**（用户红线 300 s，直接判死）。
2. **头文件不自包含**：项目头现在是"靠包含顺序"的老式头（例如 `text_layout_cache.hpp`
   需要调用方先包含 `common.hpp` 的 `NearlyEqual`）。逐文件模块要求每个头**自包含**，
   否则每个模块单元都要自己凑一堆前置 include，等于把顺序依赖搬到 112 个文件里。
3. **std/CRT 只准进 GMF**：见 R57。逐文件模块同样要守住"std 不导出"，否则
   C2011/C2572/C1117。要用 `import std;` 来替代文本包含，得先把 111 个头里的
   `<...>` 全部换成 `import std;`（并且消费端也要一致）。
4. **协程**：`<coroutine>` 只能由单一模块单元在 purview 导出（否则 `coroutine_handle<T>`
   跨分区变成不同类型）；逐文件模块必须给协程相关头（`console.hpp` / `host.hpp` /
   `ui_component.hpp`）单独设计归属。

**结论**：先做"头自包含"（`tools/selfcontained.py` 全绿），再谈逐文件模块；
顺序反了必然回到 1.31 GB / 20 分钟那条死路。

**参考数据**：per-file 分区试运行证据在 `build/`（未入库），R57 验收数字在
`artifacts/selftest/three_parts.txt`。

## TODO-2026-11-15(b) — `ui_scrollbar_controls_test` 5s hover 段改确定性

**状态**：未做（用户 2026-11-15 决定先不做，记档）。

**现象**：`ui_scrollbar_controls_test.exe --auto --exit-after-tests` 有一次 `exit=1`，
之后连续 4 次 `exit=0`，复现不出来。失败点在新加的 R36 "5 秒 hover 窗口"
（每 900ms 切一次 `SetHostHovered/OnHover`，断言窗口内 `laneDraws>0`）。

**根因判断**：该窗口用**墙钟**推进（900ms 切换 + 5s 结束），在刚构建完/机器忙时
边界采样会落在"条已淡入到 opacity=1 且不再变化"的区间 → 窗口内 0 次 lane 重绘 →
断言失败。属于测试自身依赖真实时序，不是产品回归（Lane 本体已验证正常：
`lane=1 z=content+1`、拖 thumb 时 `laneDrawsDelta=150`、内容层 `rebuilds=0`）。

**修法（要做的）**：把这段改成**用测试自己的帧计数/虚拟时钟推进**，不要
`sleep_for`/墙钟窗口：
- hover 切换按"帧数"（例如每 30 帧切一次）而不是 900ms；
- 窗口按"帧数"结束（例如 180 帧）而不是 5s；
- 断言改成统计窗口内 lane 重绘次数 > 0（当前已是），并额外断言切换过程中
  opacity 出现过中间值（证明确实有动画在跑），避免"全是稳态"也判绿。

**验收**：连跑 10 次 `--auto --exit-after-tests` 全 exit=0（现在是 4/5 级别的不稳定）。
