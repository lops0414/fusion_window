#ifndef FUSION_PLATFORM_UI_WINDOW_HPP
#define FUSION_PLATFORM_UI_WINDOW_HPP

// 鍙鐢ㄧ殑 UI 绐楀彛瀹夸富锛坴2锛氫笌 demo 鍚屼竴濂楃嚎绋嬫ā鍨嬶級銆?
//
// 杩欎竴灞傚彧鍋氥€岀獥鍙?+ 璁惧 + 绾跨▼銆嶈鍋氱殑浜嬶細
//   娉ㄥ唽绐楀彛绫?路 寤?D3D11/DXGI/DComp/D2D/DWrite 璁惧 路 璺戞覆鏌撶嚎绋?路
//   鎶?WM_* 鎼垚鍛戒护 路 resize 鎻℃墜 路 姣忓抚 Present 路 甯ц鏃?路 DPI 路 鍏夋爣 路 IME 鎻掑叆绗︺€?
// 瀹冧笉鍏冲績鍦烘櫙閲屾憜浜嗕粈涔堚€斺€斿満鏅敱璋冪敤鏂归€氳繃 UiWindowHooks::buildHost 娉ㄥ叆銆?
//
// 绾跨▼妯″瀷锛堜笌 demo 瀹屽叏涓€鑷达紝瑙?docs/FRAME_SCHEDULING.md 搂1锛夛細
//   UI 绾跨▼    锛氱函娑堟伅娉点€傚彧鍋氫袱浠跺悓姝ョ殑浜嬧€斺€擶M_NCHITTEST/WM_NCCALCSIZE 杩欑被
//                绯荤粺瑕佹眰绔嬪嵆鍥炵瓟鐨勬秷鎭紝浠ュ強绐楀彛绾跨▼涓撳睘鐨勭郴缁熻皟鐢紙鎻掑叆绗︼級銆?
//   娓叉煋绾跨▼   锛氭嫢鏈?UiHost 涓庡叏閮?GPU 璧勬簮銆傛帓绌哄懡浠ら槦鍒楋紙鍚妸 CmdWin32Message
//                鍐嶅杺缁?host->HandleWin32Message锛夆啋 闇€瑕佹椂鐢讳竴甯?鈫?Present 鈫?绛夊敜閱掋€?
//
// 涓轰粈涔堝繀椤昏繖鏍凤細鐢诲粖浠ュ墠鏄崟绾跨▼銆佸湪 WM_PAINT 閲岀敾銆傞偅鏍锋病鏈?娓叉煋绾跨▼甯?杩欎釜姒傚康锛?
// 瀹冪殑 peakMs/over 鏍规湰涓嶈兘鐢ㄤ簬 R15 楠屾敹锛岃緭鍏ュ欢杩熶篃琚?Present 缁戞灦銆?
//
// 纭害鏉燂細鑷粯鏍囬鏍忎笌鑿滃崟鏉℃槸鍚屼竴灞傦紙titleVisual锛夛紝涓斿繀椤讳綅浜?UiHost 灞備箣涓嬨€?
// 瑙?docs/WINDOW_LAYER.md 搂3锛氳繖鏉¤鐮村潖鍗抽獙鏀朵笉鍚堟牸銆?

#include "platform/dwm.hpp"
#include "platform/text_service.hpp"
#include "fusion/ui/core/concurrency.hpp"
#include "fusion/ui/api/native_ui.hpp"

#include <windows.h>
#include <windowsx.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace fusion::platform {

	// 闄?绐楀彛閲岃鏀惧師鐢?Win32 瀛愭帶浠?鐨勭獥鍙ｅ锛屼竴寰嬬敤 WS_EX_NOREDIRECTIONBITMAP锛?
	// 涓嶅垎閰?DWM 閲嶅畾鍚戜綅鍥撅紝绐楀彛鍐呭鍙敱浜ゆ崲閾?DComp 鍚堟垚锛屽皯涓€娆℃暣绐楁嫹璐濄€?
	// 灏戜竴寮犲叏灞忓ぇ灏忕殑浣嶅浘銆傜函鑷粯绐楀彛锛堢敾寤娿€佸ぇ澶氭暟搴旂敤绐楀彛锛夐兘璇ヨ繖涔堝紑銆?
	//
	// 鍙嶈繃鏉ワ紝鑰佸紡 Win32 鎺т欢锛堝師鐢?EDIT / BUTTON / COMBOBOX / ListView 绛夛級鏄敾鍦?
	// 閲嶅畾鍚戣〃闈笂鐨勶細涓€鏃﹀幓鎺夎繖寮犱綅鍥撅紝瀹冧滑灏辨槸**涓嶅彲瑙?*鐨勶紝鑰屼笖涓嶆姤浠讳綍閿欍€?
	// demo 闇€瑕佸吋瀹硅繖绫绘帶浠讹紝鎵€浠ラ偅閲屽繀椤绘妸 noRedirectionBitmap 璁炬垚 false銆?
	// 鐢ㄥ畯缁欐暣浣撻粯璁ゅ€硷紝鏂逛究涓€娆℃€у垏鎹紙涔熸柟渚挎帓鏌?鏌愪簺瀛愭帶浠剁湅涓嶈"锛夈€?
#ifndef FUSION_UI_WINDOW_NOREDIRECTION_BITMAP
#define FUSION_UI_WINDOW_NOREDIRECTION_BITMAP 1
#endif

	// 涓€灞?= 涓€寮犲彲缁樺埗琛ㄩ潰 + 涓€涓粯鍒跺洖璋冦€傛寜 vector 椤哄簭鑷簳鍚戜笂鍚堟垚銆?
	struct UiWindowLayer {
		enum class Surface { SwapChain, Composition };  // 鏈€搴曞眰閫氬父鏄氦鎹㈤摼锛屽叾浣欒蛋 DComp surface
		enum class Role { Host, App };                  // Host锛氱敱鏈眰鐢?UiHost锛汚pp锛氫氦缁欏洖璋冭嚜缁?
		Surface surface = Surface::Composition;
		Role role = Role::App;
		// App 灞傜殑缁樺埗锛坉emo锛氱敾甯冮噷鐨勭綉鏍?鍑嗘槦/鍛戒腑鏍囪锛涙爣棰樻爮鐨勪綅鍥句笌鏂囧瓧锛夈€?
		std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F& bounds)> draw;
		// Host 灞傞澶栧喅瀹氱粯鍒跺尯鍩燂紙demo 鐢?VisibleUiBounds 瑁佸壀锛岀敾寤婇摵婊″鎴峰尯锛夈€?
		std::function<D2D1_RECT_F()> hostBounds;
	};

	struct UiWindowConfig {
		const wchar_t* title = L"Fusion UI";
		const wchar_t* className = L"FusionUiWindowClass";
		int logicalWidth = 960;
		int logicalHeight = 600;
		bool resizable = true;
		bool startMaximized = false;
		// 鑷粯鏍囬鏍忥細鍘绘帀绯荤粺鏍囬鏍忎笌杈规锛屽鎴峰尯瑕嗙洊鏁寸獥銆?
		bool customCaption = false;
		float captionHeight = 36.0f;
		float captionButtonsWidth = 138.0f;
		// 娓呭睆鑹诧細鏈€搴曞眰锛堜氦鎹㈤摼锛夌殑鑳屾櫙銆?
		D2D1_COLOR_F clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		// 鑷簳鍚戜笂鐨勫眰銆傜┖ = 鍗曚釜 Host 灞傞摵鍦ㄤ氦鎹㈤摼涓婏紙鐢诲粖鐢ㄧ殑灏辨槸榛樿锛夈€?
		std::vector<UiWindowLayer> layers;
		// 涓嶅垎閰?DWM 閲嶅畾鍚戜綅鍥撅紙WS_EX_NOREDIRECTIONBITMAP锛夈€傞粯璁よ窡闅忕紪璇戞湡瀹忥紱
		// 绐楀彛閲岃鏀惧師鐢?Win32 瀛愭帶浠舵椂蹇呴』鏄惧紡璁?false锛屽惁鍒欓偅浜涙帶浠朵笉鍙銆?
		bool noRedirectionBitmap = FUSION_UI_WINDOW_NOREDIRECTION_BITMAP != 0;
		// R52：System + extendIntoClientArea 下保护 DWM 三键像素。ui::App 的正式路径
		// 会置 true：每层画完后把 DWM caption 三键矩形擦成透明，DWM 的按钮像素就不会
		// 被应用画的内容盖住（band 只允许画到三键左边界，R7）。
		bool protectDwmCaptionButtons = false;
		// WS_CLIPCHILDREN锛氬瓙绐楀彛鍗犵殑鐭╁舰鐖剁獥鍙ｄ笉鍐嶇敾涓€閬嶃€傜獥鍙ｉ噷鏀惧師鐢熸帶浠堕潰鏉?
		// 鏃跺繀椤诲紑鐫€ 鈥斺€?鍏虫帀鏃剁埗绐楀彛姣忓抚鎶婇潰鏉块偅鍧楅噸鐢讳竴娆★紝闈㈡澘浼氶棯銆佷細闇插簳
		// 锛堝疄娴嬶細鍘绘帀杩欎竴浣嶏紝宸︿晶闈㈡澘鐩存帴琚埗绐楀彛鍐呭鐩栨帀锛夈€?
		bool clipChildren = true;
		// 鏄惁鐢辩獥鍙ｅ眰鎵樼 TSF/IME锛堥粯璁?true锛岀敾寤婁笌绾嚜缁樼獥鍙ｇ洿鎺ュ彈鐩婏級銆?
		// demo 淇濈暀鍩虹嚎鑷繁鐨?TSF 鍒濆鍖?缁戝畾/鐒︾偣/鍏抽棴搴忓垪锛堣 demo/main.cpp锛夛紝
		// 杩欓噷蹇呴』璁?false锛氬惁鍒欏眰浼氬啀 Init 涓€娆°€佸啀缁戜竴娆★紝鍚屼竴绐楀彛鍑虹幇涓ゅ
		// TSF 瀹㈡埛绔紝鐒︾偣鍜屽€欓€夌獥浼氫簰鐩歌鐩栥€傚叧鎺夊悗灞傜殑 InitTextService /
		// AttachTextServiceHost / kHostReadyMessage / kTextInputFocusMessage /
		// 鐒︾偣缁戝畾 / ShutDownTextService / 绯荤粺鎻掑叆绗?鍏ㄩ儴涓嶅弬涓庛€?
		bool manageTextService = true;
		// 绐楀彛鍥炬爣锛堝彲閫夛級锛氱┖ = 鐢?App 鍦ㄥ缓绐楀悗濉郴缁熼粯璁?IDI_APPLICATION銆?
		// 鍙敤浜?WM_SETICON锛屼换鍔℃爮/Alt-Tab/DWM 鏍囬鏍忚瀹冿紱涓嶅弬涓庤嚜缁樸€?
		HICON iconSmall = nullptr;
		HICON iconBig = nullptr;
		// 璋冭瘯鐢ㄥ彸涓婅 "Dirty redraws" 娴眰锛圧15 鍙栬瘉锛夈€傞粯璁ゅ叧锛宒emo 鏄惧紡寮€銆?
		bool showDiagnostics = false;
		// 绐楀彛澶栬锛圧30锛夛細鎵╁睍甯?/ 鑷粯鏍囬鏍?/ 娣辫壊 / 鏍囬鏍忎笌杈规棰滆壊銆?
		// 榛樿鍏ㄥ叧 = 绯荤粺鏍囬鏍忎笌绯荤粺閰嶈壊锛涜繍琛屾湡鐢?ui::App::frame 灞炴€ч噸鏂颁笅鍙戙€?
		dwm::FrameSpec frame;
	};

	// 杩欎竴灞傝嚜宸卞鐞嗙殑妗嗘灦鍛戒护銆傚簲鐢ㄧ殑涓氬姟鐘舵€佽蛋 UiWindowHooks::onCommand銆?
	struct FrameCommand {
		enum class Kind { Win32Message, Resize, Quit };
		Kind kind = Kind::Win32Message;
		HWND hwnd = nullptr;
		UINT msg = 0;
		WPARAM wParam = 0;
		LPARAM lParam = 0;
		int width = 0;
		int height = 0;
	};

	struct UiWindowHooks {
		// 娓叉煋绾跨▼锛氳澶囧氨缁悗寤哄満鏅涓汇€?
		// 銆愬純鐢ㄣ€戠敤鎴疯嚜甯﹀涓荤殑鍏ュ彛锛坓allery/demo 杩佺Щ鏈燂級銆傛柊浠ｇ爜涓嶈璁剧疆瀹冿細
		// 鍦烘櫙搴旂敱 ui::App 鎷ユ湁锛圓pp(config, hooks) 涓嶈 buildHost锛孯oot() 鍙敤锛夈€?
		// M1 瀹屾垚鍚庡垹闄ゃ€侫pp 鑷繁瀹夎鐨?buildHost 浼氬悓鏃剁疆 appOwnsScene=true銆?
		std::function<std::unique_ptr<ui::UiHost>(ui::GraphicsContext, ui::HostCallbacks)> buildHost;
		// App 鎷ユ湁鍦烘櫙鏃剁敱 App 缃?true锛氬钩鍙版嵁姝ゅ尯鍒?鍐呴儴瀹夸富"涓?寮冪敤鐨勫閮ㄥ涓?銆?
		bool appOwnsScene = false;
		// UI 绾跨▼锛氱獥鍙ｅ缓濂戒箣鍚庯紙寤哄瓙绐楀彛銆佹寕 TSF銆佽鐒︾偣閮藉湪杩欓噷锛夈€?
		// 娓叉煋绾跨▼鍦ㄥ畠**杩斿洖涔嬪悗**鎵嶅惎鍔細demo 瑕佸湪杩欓噷鎶?DComp 鐩爣瀛愮獥鍙ｅ缓鍑烘潵銆?
		std::function<void(HWND)> onCreated;
		// UI 绾跨▼鍚屾锛氬湪鏁翠釜 UiWindowProc 鐨?*鏈€鍓嶉潰**璋冪敤锛堝厛浜庡眰鐨勪换浣曢€昏緫锛夈€?
		// 杩斿洖 true 琛ㄧず搴旂敤宸茬粡澶勭悊骞剁粰鍑?LRESULT锛屽眰鐩存帴杩斿洖瀹冿紱杩斿洖 false 鎵嶈蛋灞傘€?
		// 杩欐槸缁?鏁村鑷绐楀彛杩囩▼"鐣欑殑鍏ュ彛锛堣嚜缁樻爣棰樻爮鎷栧姩銆佽竟妗嗙缉鏀俱€佸師鐢熻彍鍗曗€︼級銆?
		// 绾︽潫锛氬彧鑳藉仛绐楀彛绾跨▼璇ュ仛鐨勪簨锛?*涓嶈纰?UiHost**銆?
		std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)> windowProc;
		// 娓叉煋绾跨▼锛欴Comp / 浜ゆ崲閾捐缁戝畾鐨?HWND銆俤emo 缁戣嚜宸辩殑鐢诲竷瀛愮獥鍙ｏ紝
		// 杩欐牱 `UiHost` 涓庤嚜缁樻爣棰樻爮浠嶇劧鍚堟垚鍦ㄥ悓涓€寮犵洰鏍囦笂銆傝繑鍥?0 琛ㄧず鐢ㄩ《灞傜獥鍙ｃ€?
		// 娉ㄦ剰锛氳繑鍥為潪椤跺眰绐楀彛鏃朵氦鎹㈤摼蹇呴』鏄?CreateSwapChainForComposition锛堝眰鑷姩鍒囨崲锛夈€?
		std::function<HWND(HWND topLevel)> compositionTarget;
		// 娓叉煋绾跨▼锛歎iHost 鐨勯€昏緫瑙嗗彛锛堥粯璁ゆ暣涓鎴峰尯锛夈€俤emo 鐨勭晫闈㈣宸︿晶鍘熺敓闈㈡澘
		// 鍜岃嚜缁樻爣棰樻爮澶瑰湪涓棿锛屾墍浠ヨ繖閲岃繑鍥為偅鍧楀唴瀹圭煩褰紱鐢诲粖涓嶈锛岃涓轰笉鍙樸€?
		std::function<D2D1_RECT_F()> hostViewport;
		// 渲染线程：每帧根背景色（主题切换要改 swapchain clear color；不设则用 config.clearColor）。
		std::function<D2D1_COLOR_F()> clearColor;
		// 娓叉煋绾跨▼锛氬彸涓婅璇婃柇娴眰鐨勯敋鐐癸紙榛樿璺?hostViewport锛夈€俤emo 鐨勫満鏅鍙?
		// 涓轰簡鍗＄墖瀵归綈鍋氫簡鍙嶆墿锛屼絾娴眰蹇呴』璐村湪 caption 涓嬫柟锛屾墍浠ュ崟鐙粰涓€涓煩褰€?
		std::function<D2D1_RECT_F()> overlayViewport;
		// UI 绾跨▼鍚屾锛氬厛浜庢鏋跺鐞嗘秷鎭紱杩斿洖 true 琛ㄧず宸茬粡鍚冩帀銆?
		// 绾︽潫锛氬彧鑳藉仛绐楀彛绾跨▼璇ュ仛鐨勪簨锛?*涓嶈纰?UiHost**銆?
		std::function<bool(HWND, UINT, WPARAM, LPARAM)> onMessage;
		// UI 绾跨▼鍚屾锛氳嚜缁樻爣棰樻爮鐨勫懡涓紙鑿滃崟鏉＄儹鍖恒€佹爣棰樻爮鎸夐挳锛夈€?
		// 鍙厑璁歌鍘熷瓙閲忔垨鍙鍑犱綍锛屼笉鑳界 UiHost銆?
		std::function<LRESULT(HWND, POINT clientPt, const RECT& client)> onHitTest;
		// UI 绾跨▼鍚屾锛氬繀椤荤珛鍗冲洖绛旂殑鍏跺畠娑堟伅锛堝師鐢熻彍鍗曡繃婊ゃ€乀SF 鍚屾璇锋眰锛夈€?
		std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT& result)> onSyncMessage;
		// 娓叉煋绾跨▼锛氫笟鍔″懡浠わ紙demo 鐨勯鑹?缃戞牸/鍑嗘槦鍗婂緞/鍛戒腑鏍囪鈥︹€︼級銆?
		std::function<void(const FrameCommand&)> onCommand;
		// 娓叉煋绾跨▼锛氭瘡甯т竴娆★紝鍦ㄥ竷灞€涓庣粯鍒朵箣鍓?鈥斺€?搴旂敤鎺ㄨ繘鑷繁鐨勫姩鐢?杩涘害銆?
		std::function<void(ui::UiHost&)> onFrame;
		// 娓叉煋绾跨▼锛氫竴甯?Present 涔嬪悗銆?
		std::function<void()> onAfterPresent;
		// 娓叉煋绾跨▼锛氶€€鍑哄墠銆?
		std::function<void()> onShutdown;
		// 娓叉煋绾跨▼锛氭鍒绘槸鍚﹁繕闇€瑕佷笅涓€甯э紙鑷銆佸畾鏃堕┍鍔ㄨ繖绫婚潪鍔ㄧ敾闇€姹傦級銆?
		// 娌℃湁瀹冿紝绌洪棽鏃跺惊鐜細绛?INFINITE锛宱nFrame 灏卞啀涔熶笉浼氳璋冪敤銆?
		std::function<bool()> wantsFrame;
		// 娓叉煋绾跨▼锛氶鐑挬瀛愩€傚満鏅笉鍐嶆槸瀹夸富瀛愮被鏃讹紙App 鎷ユ湁 UiHost銆佸満鏅彧鏄?
		// host 鐨勪娇鐢ㄨ€咃級锛屽涓昏櫄鍑芥暟璺緞娌℃硶琚噸鍐欙紝鏀圭敱杩欎笁涓挬瀛愰┍鍔ㄩ鐑細
		//   warmupPending() 杩樻湁娌℃湁棰勭儹鍗曞厓锛泈armupPass() 鍒囧埌涓嬩竴涓崟鍏冨苟鏍囪剰
		//   锛堣繑鍥?false = 缁撴潫锛夛紱warmupFinish() 鏀跺熬锛堝洖鍒扮涓€椤碉級銆?
		// 鍙璁句簡 warmupPending 灏辫蛋閽╁瓙锛沀iHost 鐨?WarmupPending/
		// PrepareWarmupPass/FinishWarmup 铏氬嚱鏁拌矾寰勫師鏍蜂繚鐣欑粰鏃у涓伙紙demo锛夈€?
		std::function<bool()> warmupPending;
		std::function<bool()> warmupPass;
		std::function<void()> warmupFinish;
		// 娓叉煋绾跨▼锛欴2D 宸ュ巶瀹炰緥銆備负绌烘椂绐楀彛灞傝嚜寤轰竴涓紙gallery/demo 鐨勭幇鐘讹級銆?
		// App 鎶婅嚜宸辩殑鎺т欢宸ュ巶娉ㄥ叆杩涙潵锛屼繚璇併€屾帶浠跺缓鐨勮祫婧愩€嶄笌銆岃澶囦笂涓嬫枃銆嶅悓婧愶細
		// Direct2D 瑙勫畾涓€璧蜂娇鐢ㄧ殑瀵硅薄蹇呴』鏉ヨ嚜鍚屼竴涓伐鍘傚疄渚嬶紝涓ゅ宸ュ巶骞剁敤鏃讹紝
		// 鎺т欢鐢ㄥ伐鍘?B 寤虹殑 PathGeometry 鍦ㄥ伐鍘?A 鐨勮澶囦笂涓嬫枃涓?DrawGeometry 浼氳
		// 鏁村抚 EndDraw 杩斿洖 D2DERR_WRONG_FACTORY(0x88990012)锛屽叾鍚庡綍杩涘懡浠ゅ垪琛ㄧ殑
		// 缁樺埗鍛戒护鍏ㄩ儴琚涪寮冿紙琛ㄧ幇涓哄姩鎬佹帶浠朵箣鍚庣殑闈欐€佸厔寮熸暣娈垫秷澶憋級銆?
		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
	};

	// 绐楀彛杩囩▼ / 鍏跺畠绾跨▼鍚戞覆鏌撶嚎绋嬫姇閫掑懡浠ょ殑鍏ュ彛锛堝唴閮ㄥ氨鏄槦鍒?+ Notify锛夈€?
	class UiWindowLoop {
	public:
		static UiWindowLoop& Instance();
		void PostCommand(FrameCommand command);
		void RequestRedraw();
		void Quit();
		[[nodiscard]] bool Running() const;
		// resize 涓婂睆淇″彿锛欳apture 鎷垮簭鍙?鈫?鎶?Resize 鍛戒护 鈫?WaitResizeDone(搴忓彿)銆?
		// 涓庡熀绾?g_ResizeDoneEvent 鍚岃涔夛細UI 绾跨▼闃诲鍒版柊灏哄鐨勭涓€甯?Present 瀹屾垚銆?
		[[nodiscard]] LONG CaptureResizeSignal() const;
		bool WaitResizeDone(LONG expected, DWORD timeoutMs);
	};

	// 闃诲寮忚窇娑堟伅寰幆锛岄€€鍑虹爜鍘熸牱杩斿洖銆?
	int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks);

	// 绐楀彛绾跨▼锛氱郴缁熸爣棰樻爮涓夐敭鐨?client 鐭╁舰锛坉emo 鐨?GPU 鏍囬鏍忕敤锛夈€?
	// 搴旂敤灞備笉鐩存帴纰?DwmGetWindowAttribute锛涘敮涓€瀹炵幇鏉ヨ嚜 platform/dwm.hpp銆?
	[[nodiscard]] inline RECT CaptionButtonBounds(HWND hwnd) {
		return dwm::CaptionButtonBounds(hwnd);
	}


	// R37 璇婃柇锛氬彧璇?NC 鎷栧姩/鐐瑰嚮鐘舵€佹満銆?
	inline std::ostream* NcTrace() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_NC_TRACE")) {
				file.open(path, std::ios::app);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}
	namespace detail {
		// R37.1锛氭暣鏉?band 鎸変笅鏈Щ鍔?鈫?浜ゅ涓绘墦寮€鑿滃崟椤广€?
		inline constexpr UINT kMenuOpenMessage = WM_APP + 0x7D;
		inline constexpr UINT kMenuCloseMessage = WM_APP + 0x7E;

		using Microsoft::WRL::ComPtr;

		// 涓€涓悎鎴愬眰鐨勮繍琛屾椂璧勬簮銆?
		struct LayerState {
			UiWindowLayer spec;
			ComPtr<IDCompositionVisual> visual;
			ComPtr<IDCompositionSurface> surface;
			D2D1_RECT_F bounds{};  // 閫昏緫鍧愭爣
		};

		struct WindowState {
			HWND hwnd = nullptr;
			UiWindowConfig config;
			UiWindowHooks hooks;
			// 褰撳墠鐢熸晥鐨勭獥鍙ｅ瑙傦紙绐楀彛绾跨▼璇诲啓锛涜繍琛屾湡鐢?kApplyFrameMessage 鏇存柊锛夈€?
			dwm::FrameSpec frame;

			// GPU锛堝叏閮ㄥ綊娓叉煋绾跨▼锛?
			ComPtr<ID3D11Device> d3dDevice;
			ComPtr<ID3D11DeviceContext> d3dContext;
			ComPtr<IDXGISwapChain1> swapChain;
			ComPtr<IDCompositionDevice> dcompDevice;
			ComPtr<IDCompositionTarget> dcompTarget;
			ComPtr<IDCompositionVisual> rootVisual;
			// compositionTarget 閽╁瓙鎸囧畾銆丏Comp / 浜ゆ崲閾剧湡姝ｇ粦瀹氱殑绐楀彛锛堝彲鑳芥槸瀛愮獥鍙ｏ級銆?
			HWND targetHwnd = nullptr;
			// 鐩爣涓嶆槸椤跺眰绐楀彛鏃讹紝浜ゆ崲閾惧繀椤绘槸 CreateSwapChainForComposition锛?
			// 鐢?DComp 瑙嗚鎵胯浇锛堜笌 demo 鍘熸潵鐨?mainVisual 涓€鑷达級銆?
			bool swapChainComposition = false;
			ComPtr<IDCompositionVisual> swapChainVisual;
			ComPtr<ID2D1Factory1> d2dFactory;
			ComPtr<ID2D1Device> d2dDevice;
			ComPtr<ID2D1DeviceContext> d2dContext;
			ComPtr<IDWriteFactory> dwriteFactory;
			ComPtr<ID2D1Bitmap1> swapChainTarget;
			// R52：DWM 三键保护（客户区逻辑坐标）与 1×1 擦除源位图。
			D2D1_RECT_F protectedCaptionRect{};
			ComPtr<ID2D1Bitmap1> captionEraseBitmap;
			std::vector<LayerState> layers;
			// 鏈抚鑺卞湪 EndDraw锛圖2D 鎵ц鎵规 + 琛ㄩ潰鎻愪氦锛変笂鐨勭嚎绋?CPU 鏃堕棿銆?
			// 涔嬪墠 ReportFrameDrawTime 鍙紶浜嗕袱涓弬鏁帮紝phases.endDraw 鎭掍负 0鈥斺€?
			// 浜庢槸"瓒呴绠楀抚鐨?endDraw 寰堝ぇ"杩欑鍒よ姘歌繙璇讳笉鍒颁笢瑗裤€?
			double lastEndDrawCpuMs = 0.0;

			std::unique_ptr<ui::UiHost> host;
			// P0-2: hosts whose frame-request callback was still in flight at Unbind
			// (bounded 2ms wait timed out). Never destroyed while the callback may
			// still touch them; reaped on a later loop or leaked at process exit.
			std::vector<std::unique_ptr<ui::UiHost>> pendingHosts;
			std::atomic<ui::UiHost*> publicHost{ nullptr };
			// 鐒︾偣钀藉埌鍝釜杈撳叆妗嗭細娓叉煋绾跨▼鍐欍€乁I 绾跨▼璇伙紙缁?TSF 瀛樺偍鐢級銆?
			std::atomic<ui::detail::TextInput*> pendingBind{ nullptr };
			float dpiScale = 1.0f;

			// 璺ㄧ嚎绋嬮偖绠?
			fusion::core::PmrRecyclingSPSCQueue<FrameCommand> commands;
			fusion::core::FutexEvent wake;
			// 涓€娆?resize 鐪熺殑"涓婂睆"涔嬪悗鎵嶉€氱煡锛歎I 绾跨▼闃诲绛夊畠锛?
			// 閬垮厤绐楀彛宸茬粡鍙樺ぇ銆佹柊甯ц繕娌?Present 涔嬮棿闇插嚭閲嶅畾鍚戣〃闈紙缂╂斁闂儊锛夈€?
			fusion::core::FutexEvent resizeDone;
			std::atomic<bool> quitRequested{ false };
			std::atomic<bool> redrawRequested{ false };
			std::atomic<bool> resizePending{ false };
			std::atomic<int> resizeWidth{ 0 };
			std::atomic<int> resizeHeight{ 0 };
			std::atomic<bool> running{ false };
			std::atomic<bool> deviceReady{ false };
			// 閿洏淇グ閿姸鎬侊細**蹇呴』**鍦?UI 绾跨▼鐨?WM_KEYDOWN 閲屽彇锛圙etKeyState 瀵?
			// 娌℃湁杈撳叆闃熷垪鐨勬覆鏌撶嚎绋嬪彧浼氳繑鍥?0锛孋trl+Z/Ctrl+A 浼氬叏閮ㄥけ鏁堬級锛屾覆鏌撶嚎绋嬭銆?
			std::atomic<bool> ctrlDown{ false };
			std::atomic<bool> shiftDown{ false };
			std::atomic<bool> altDown{ false };
			// R37.1锛氭暣琛屾嫋鍔ㄧ殑鎸変笅鐘舵€侊紙鍙湪绐楀彛绾跨▼璇诲啓锛夈€?
			POINT captionPressClient{ 0, 0 };
			RECT captionPressRect{ 0, 0, 0, 0 };
			bool captionPressInBand = false;
			bool captionPressMoved = false;
			bool captionPressCaptured = false;   // R37.1锛歜and 鍐呮寜涓嬪悗鑷繁鎹曡幏锛岄槇鍊煎悗鎵嶈蛋绯荤粺绉诲姩
			bool captionSystemMove = false;
			// R46 #2锛氫竴娆℃寜涓嬪彧鍏佽鎶曢€掍竴鏉?kMenuOpenMessage銆傝繖鏉℃寜涓嬩細鍚屾椂鏀跺埌
			// 瀹㈡埛鍖?WM_LBUTTONUP / WM_NCLBUTTONUP / WM_EXITSIZEMOVE 涓殑澶氭潯锛?
			// 浠ュ墠姣忔潯閮芥姇涓€娆★紝瀹夸富灏变細"寮€鈫掑叧"涓ゆ銆傛寜涓嬫椂娓呴浂锛屾姇閫掑悗缃綅銆?
			bool captionMenuOpenQueued = false;
			// R13锛氳嚜缁樹笁閿蛋闈炲鎴峰尯鍛戒腑锛圚TMINBUTTON/HTMAXBUTTON/HTCLOSE锛夈€?
			// 绯荤粺鍥犳涓嶅彂瀹㈡埛鍖洪紶鏍囨秷鎭紝骞冲彴璐熻矗鎶?NC 榧犳爣杞垚瀹㈡埛绔秷鎭杺缁?
			// ui::TitleBar 鐨勬帶浠讹紝骞跺湪鎸変笅鏃惰嚜宸辨崟鑾?閲婃斁锛屼繚璇佹渶鐭矾寰勬槸
			// down 鈫?up 鈫?鎺т欢 OnClick锛堢獥鍙ｅ姩浣滀粛鐢?app.minimize()/close() 鎵ц锛夈€?
			bool ncButtonHovered = false;
			// R47：平台合成的 NC move 回放给宿主时抑制 band 输入（伪造坐标不是真实指针）。
			bool suppressHostBandInput = false;
			bool ncButtonPressed = false;
			// R13锛欰pp 鍥炬爣鎸変笅鍙疆浣嶏紝寮瑰嚭绯荤粺鑿滃崟鏀惧埌鎶捣鏃跺仛銆傛寜涓嬫椂灏?TrackPopupMenu
			// 浼氭妸杩欐鐐瑰嚮鐨?WM_NCLBUTTONUP 鐏岃繘鑿滃崟寰幆锛岃彍鍗曞彲鑳借鑷繁鐨勬姮璧风珛鍒婚€変腑
			// 骞跺叧鎺夛紙瀹炴祴鎷夸笉鍒拌彍鍗曠獥鍙ｏ級锛涙姮璧锋椂鎵撳紑涓庡師鐢?鏉炬墜鍑鸿彍鍗?涓€鑷淬€?
			bool ncSystemMenuArmed = false;
			std::thread renderThread;

			// IME 鎻掑叆绗︼細娓叉煋绾跨▼鍙戝竷锛孶I 绾跨▼鎵ц绯荤粺璋冪敤锛圕reateCaret 鏄獥鍙ｇ嚎绋嬩笓灞烇級銆?
			std::atomic<int> caretX{ 0 };
			std::atomic<int> caretY{ 0 };
			std::atomic<int> caretHeight{ 0 };
			std::atomic<bool> caretValid{ false };
			std::atomic<bool> caretDirty{ false };
		};

		inline WindowState*& StatePtr() {
			static WindowState* state = new WindowState();
			return state;
		}

		inline WindowState& State() {
			return *StatePtr();
		}

		// Deterministic teardown for leak-checking: call only after the message
		// loop exited and the render thread joined (RunUiWindowLoop done).
		inline void ReleaseWindowState() {
			if (StatePtr() != nullptr) {
				delete StatePtr();
				StatePtr() = nullptr;
			}
		}

		// R46 #2锛氭妸"杩欎竴娆＄偣鍑昏鎵撳紑鑿滃崟"鍚堝苟鎴愪竴娆°€傚涓秷鎭矾寰?
		// 锛堝鎴峰尯 WM_LBUTTONUP / WM_NCLBUTTONUP / WM_EXITSIZEMOVE锛夐兘浼氳蛋鍒拌繖閲岋紝
		// 浣嗕竴娆℃寜涓嬪彧鑳戒骇鐢熶竴娆?toggle銆俻oint 鏄鎴峰尯鍍忕礌鍧愭爣銆?
		inline void QueueCaptionMenuOpen(HWND hwnd, WindowState& state, POINT clientPt) {
			if (state.captionMenuOpenQueued) {
				return;
			}
			state.captionMenuOpenQueued = true;
			FrameCommand command;
			command.kind = FrameCommand::Kind::Win32Message;
			command.hwnd = hwnd;
			command.msg = kMenuOpenMessage;
			command.wParam = 0;
			const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
			command.lParam = MAKELPARAM(static_cast<int>(clientPt.x / dpi), static_cast<int>(clientPt.y / dpi));
			state.commands.push(command);
			state.wake.Notify();
			state.redrawRequested.store(true, std::memory_order_relaxed);
		}

		// R13锛氭妸闈炲鎴峰尯鐨勯紶鏍囨秷鎭浆鎴愬鎴风娑堟伅鍠傜粰 ui::TitleBar 鐨勬帶浠躲€?
		// 鍙姇閫掋€佷笉绛夊緟锛涙覆鏌撶嚎绋嬪湪甯ч鎸夋甯歌矾寰勬淳鍙戯紙涓庣湡瀹炶緭鍏ュ悓涓€鏉¤矾锛夈€?
		inline void QueueHostInput(WindowState& state, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			FrameCommand command;
			command.kind = FrameCommand::Kind::Win32Message;
			command.hwnd = hwnd;
			command.msg = msg;
			command.wParam = wParam;
			command.lParam = lParam;
			state.commands.push(command);
			state.wake.Notify();
			state.redrawRequested.store(true, std::memory_order_relaxed);
		}

		[[nodiscard]] inline bool IsCaptionButtonHit(LRESULT hit) {
			return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE;
		}

		// R51：caption 带的真实高度 = 扩展帧实际下发的高度（frame.captionHeightLogical），
		// 不能用 config.captionHeight 的默认 36 DIP。demo 的带是 28 DIP（56px），若按 36 DIP
		// 判命中，DWM 三键下方会多出一条 16px 的"假 caption"：指针从关闭键竖直下移会先经过
		// 它并收到 NC move，把 ncButtonHovered 清掉；真正进入客户区时补发 leave 的条件已不成立，
		// 三键 hot 就停在红色（用户录屏 600ms 不淡出）。命中必须与扩展帧同高。
		[[nodiscard]] inline int CaptionBandHeightPx(const WindowState& state, float dpiScale) {
			const float logical = state.frame.captionHeightLogical > 0.0f
				? state.frame.captionHeightLogical
				: state.config.captionHeight;
			const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
			return (std::max)(1, static_cast<int>(logical * scale));
		}

		// 鏇剧敤 WM_APP + 0x51锛屼笌 demo 鐨?妯℃嫙 TSF 鍚堟垚"娴嬭瘯娑堟伅锛?x8051锛夋挒杞︼細
		// 搴旂敤鐨?windowProc 鍏堜簬灞傛墽琛岋紝浼氭妸灞傜殑鎻掑叆绗﹀悓姝ユ暣鏉″悆鎺夈€?x54 璧烽伩寮€銆?
		inline constexpr UINT kSyncCaretMessage = WM_APP + 0x54;
		// 瀹夸富鍦ㄦ覆鏌撶嚎绋嬪缓濂戒箣鍚庯紝闇€瑕佸洖鍒?UI 绾跨▼鍋?TSF 鍒濆鍖栵紙TF 绾跨▼绠＄悊鍣ㄦ槸绐楀彛绾跨▼涓撳睘锛夈€?
		inline constexpr UINT kHostReadyMessage = WM_APP + 0x52;
		// 鐒︾偣钀藉埌杈撳叆妗嗭細鎶?缁戝畾鏂囨湰瀛樺偍"杩欎欢浜嬫惉鍥?UI 绾跨▼锛圱SF API 鍏ㄦ槸绐楀彛绾跨▼鐨勶級銆?
		inline constexpr UINT kTextInputFocusMessage = WM_APP + 0x53;

		// 鍙楁帶璇婃柇锛氳浜?FUSION_WINDOW_TRACE_LOG=<path> 鎵嶈緭鍑猴紙鍐欐枃浠惰蛋寮傛鏃ュ織锛?
		// 涓嶅湪娓叉煋绾跨▼涓婂仛鍚屾 I/O锛夈€傜獥鍙ｅ眰鍑洪棶棰樻渶甯歌鐨勬槸"绐楀彛寮€鐫€浣嗕竴鐗囩櫧"锛?
		// 娌℃湁杩欎簺琛屽彧鑳介潬鐚溿€?
		inline bool TraceEnabled() {
			static const bool enabled = std::getenv("FUSION_WINDOW_TRACE_LOG") != nullptr;
			return enabled;
		}

		inline std::ostream* TraceStream() {
			// 鍑芥暟鍐呴潤鎬?*瀵硅薄**锛堜笉鏄?new 鍑烘潵鐨勬寚閽堬級锛氳繘绋嬮€€鍑烘椂鐢辨瀽鏋勫嚱鏁?
			// flush + 鍏抽棴锛屼笉瀛樺湪娉勬紡銆傝繑鍥炵殑鎸囬拡鎸囧悜杩欎釜闈欐€佸璞★紝鐢熷懡鏈熷埌绋嬪簭缁撴潫銆?
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {
					file.open(path, std::ios::binary | std::ios::trunc);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		template <typename... Args>
		inline void Trace(const utils::log_format& fmt, Args&&... args) {
			if (!TraceEnabled()) {
				return;
			}
			if (std::ostream* stream = TraceStream()) {
				utils::console(*stream, fmt, std::forward<Args>(args)...);
			}
		}

		// 涓存椂鐨勭敓鍛藉懆鏈熸帰閽堬細鍜?demo 鐨?CaptionProbeStream 鍐欏悓涓€涓枃浠躲€?
		// 鍙敤浜庣‘璁?WM_CLOSE -> DestroyWindow -> WM_DESTROY -> join 鍗″湪鍝竴姝ャ€?
		inline std::ostream* LifecycleProbeStream() {
			static std::ofstream stream = [] {
				// 鍑芥暟鍐呴潤鎬佸璞℃寔鏈夛紝涓嶅啀 new銆佷篃涓嶈蛋 utils::async_log_file锛?
				// 鏂扮増 console.hpp锛圡PMC锛夋病鏈夎繖涓嚱鏁帮紝鍫嗕笂鐨勬祦娌′汉閲婃斁灏辨槸娉勬紡銆?
				// 娌¤鐜鍙橀噺鏃朵繚鎸佹湭鎵撳紑锛岃皟鐢ㄦ柟鐩存帴璺宠繃锛岄浂寮€閿€銆?
				const wchar_t* path = _wgetenv(L"FUSION_UI_TEST_DUMP");
				if (!path || !*path) {
					return std::ofstream{};
				}
				return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		inline float QueryDpiScale(HWND hwnd) {
			const UINT dpi = hwnd ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			return dpi == 0 ? 1.0f : static_cast<float>(dpi) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
		}

		inline void DiscardTargets(WindowState& state) {
			state.swapChainTarget.Reset();
			for (auto& layer : state.layers) {
				layer.surface.Reset();
			}
			if (state.d2dContext) {
				state.d2dContext->SetTarget(nullptr);
			}
		}

		inline bool CreateDeviceResources(WindowState& state) {
			if (state.d3dDevice) {
				return true;
			}
			D3D_FEATURE_LEVEL levels[]{ D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
			const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
			if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
				levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
				&state.d3dDevice, nullptr, &state.d3dContext))) {
				return false;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			if (state.hooks.d2dFactory) {
				// App 娉ㄥ叆鐨勫伐鍘傦細蹇呴』涓庢帶浠跺垱寤哄嚑浣曟椂鐢ㄧ殑閭ｄ竴浠芥槸鍚屼竴涓疄渚嬶紝
				// 鍚﹀垯 DrawGeometry 浼氫互 D2DERR_WRONG_FACTORY 缁撴潫鏁村抚锛堣 hooks 娉ㄩ噴锛夈€?
				state.d2dFactory = state.hooks.d2dFactory;
			}
			else if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
				reinterpret_cast<void**>(state.d2dFactory.GetAddressOf())))) {
				return false;
			}
			if (FAILED(state.d2dFactory->CreateDevice(dxgiDevice.Get(), &state.d2dDevice))) {
				return false;
			}
			if (FAILED(state.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &state.d2dContext))) {
				return false;
			}
			if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
				reinterpret_cast<IUnknown**>(state.dwriteFactory.GetAddressOf())))) {
				return false;
			}
			return true;
		}

		// 浜ゆ崲閾剧殑 alpha 妯″紡锛氬悎鎴愪氦鎹㈤摼蹇呴』 PREMULTIPLIED锛圖2D 鐩爣浣嶅浘涔熻涓€鑷达紝
		// 鍚﹀垯 CreateBitmapFromDxgiSurface 鐩存帴鎷掔粷锛夈€傜粦 HWND 鏃朵繚鎸佸師鏉ョ殑 IGNORE銆?
		inline D2D1_ALPHA_MODE SwapChainAlphaMode(const WindowState& state) {
			return state.swapChainComposition ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE;
		}

		inline bool EnsureSwapChain(WindowState& state) {
			if (state.swapChain) {
				return true;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			ComPtr<IDXGIAdapter> adapter;
			if (FAILED(dxgiDevice->GetAdapter(&adapter))) {
				return false;
			}
			ComPtr<IDXGIFactory2> factory;
			if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
				return false;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			DXGI_SWAP_CHAIN_DESC1 desc{};
			desc.Width = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			desc.Height = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			desc.BufferCount = 2;
			desc.Scaling = DXGI_SCALING_STRETCH;
			desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
			desc.AlphaMode = state.swapChainComposition ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE;
			if (state.swapChainComposition) {
				return SUCCEEDED(factory->CreateSwapChainForComposition(
					state.d3dDevice.Get(), &desc, nullptr, &state.swapChain));
			}
			return SUCCEEDED(factory->CreateSwapChainForHwnd(state.d3dDevice.Get(), state.hwnd, &desc, nullptr, nullptr, &state.swapChain));
		}

		inline bool EnsureSwapChainTarget(WindowState& state) {
			if (state.swapChainTarget) {
				return true;
			}
			if (!state.swapChain || !state.d2dContext) {
				return false;
			}
			ComPtr<IDXGISurface> surface;
			if (FAILED(state.swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
				return false;
			}
			const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
				D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, SwapChainAlphaMode(state)));
			return SUCCEEDED(state.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &state.swapChainTarget));
		}

		// 鍚堟垚灞傦細DComp surface + 姣忓抚 BeginDraw/EndDraw銆?
		inline void ReleaseLayerSurfaces(WindowState& state) {
			for (auto& layer : state.layers) {
				layer.surface.Reset();
			}
		}

		inline bool EnsureDcomp(WindowState& state) {
			if (state.dcompDevice) {
				return true;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			if (FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&state.dcompDevice)))) {
				return false;
			}
			if (FAILED(state.dcompDevice->CreateTargetForHwnd(
				state.targetHwnd ? state.targetHwnd : state.hwnd, TRUE, &state.dcompTarget))) {
				return false;
			}
			if (FAILED(state.dcompDevice->CreateVisual(&state.rootVisual))) {
				return false;
			}
			return SUCCEEDED(state.dcompTarget->SetRoot(state.rootVisual.Get()));
		}

		// 寤哄眰锛氫氦鎹㈤摼灞傛槸搴曪紝鍏朵綑渚濇鐢?DComp visual 鍙犱笂鍘汇€?
		// commitVisuals=false 鐢ㄤ簬 resize锛氭柊寤虹殑 DComp surface 鏄┖鐨勶紝姝ゆ椂鎻愪氦
		// 浼氳 DWM 鍏堝悎鎴愪竴寮犵┖琛ㄩ潰锛堥粦/閫忔槑锛夆€斺€旀瘡鎷栦竴鏍奸棯涓€娆″氨鏄繖涓€傚繀椤?
		// 绛?RenderFrame 鐢诲畬銆丳resent 涔嬪悗鍐嶇粺涓€鎻愪氦锛圧enderFrame 鏈熬鐨?Commit锛夈€?
		inline bool BuildLayers(WindowState& state, bool commitVisuals = true) {
			// 绗竴娆¤繘鏉ユ椂鎸?config.layers 閾哄紑杩愯鏃跺眰琛紱涔嬪悗锛坮esize锛夊彧閲嶅缓琛ㄩ潰锛?
			// 涓嶈兘閲嶅 push锛屽惁鍒欐瘡娆＄缉鏀鹃兘浼氬鍑轰竴灞傘€?
			if (state.layers.empty()) {
				state.layers.reserve(state.config.layers.size());
				for (const auto& spec : state.config.layers) {
					LayerState layer;
					layer.spec = spec;
					state.layers.push_back(std::move(layer));
				}
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const UINT pixelWidth = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			const UINT pixelHeight = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			const float logicalWidth = static_cast<float>(pixelWidth) / state.dpiScale;
			const float logicalHeight = static_cast<float>(pixelHeight) / state.dpiScale;

			bool hasComposition = false;
			for (const auto& layer : state.config.layers) {
				if (layer.surface == UiWindowLayer::Surface::Composition) {
					hasComposition = true;
				}
			}
			// 鍚堟垚浜ゆ崲閾句篃瑕?DComp锛氬畠鑷繁灏辨槸 root 鏈€搴曚笅鐨勯偅寮犺瑙夈€?
			if ((hasComposition || state.swapChainComposition) && !EnsureDcomp(state)) {
				Trace("BuildLayers: EnsureDcomp FAILED target={} top={}\n",
					static_cast<const void*>(state.targetHwnd), static_cast<const void*>(state.hwnd));
				return false;
			}

			ComPtr<IDCompositionVisual> previous;
			if (state.swapChainComposition && state.dcompDevice) {
				// 浜ゆ崲閾捐瑙夊灚鍦ㄦ渶搴曚笅锛涘悗闈㈡墍鏈夊悎鎴愬眰閮芥寕鍦ㄥ畠涔嬩笂銆?
				// 杩欏氨鏄?demo 鍘熸潵鐨?mainVisual -> titleVisual -> uiVisual 鐨勬搴忋€?
				if (!state.swapChainVisual) {
					if (FAILED(state.dcompDevice->CreateVisual(&state.swapChainVisual))) {
						return false;
					}
					if (FAILED(state.rootVisual->AddVisual(state.swapChainVisual.Get(), FALSE, nullptr))) {
						return false;
					}
				}
				if (FAILED(state.swapChainVisual->SetContent(state.swapChain.Get()))) {
					return false;
				}
				previous = state.swapChainVisual;
			}
			for (auto& layer : state.layers) {
				layer.bounds = layer.spec.hostBounds ? layer.spec.hostBounds() : D2D1::RectF(0.0f, 0.0f, logicalWidth, logicalHeight);
				if (layer.spec.surface == UiWindowLayer::Surface::SwapChain) {
					continue;
				}
				layer.surface.Reset();
				if (FAILED(state.dcompDevice->CreateSurface(pixelWidth, pixelHeight,
					DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &layer.surface))) {
					return false;
				}
				if (!layer.visual) {
					if (FAILED(state.dcompDevice->CreateVisual(&layer.visual))) {
						return false;
					}
					layer.visual->SetContent(layer.surface.Get());
					// 鑷簳鍚戜笂锛氱涓€涓眰鎸傚埌 root锛屼箣鍚庢寕鍒板墠涓€灞備箣涓娿€?
					if (previous) {
						state.rootVisual->AddVisual(layer.visual.Get(), TRUE, previous.Get());
					}
					else {
						state.rootVisual->AddVisual(layer.visual.Get(), TRUE, nullptr);
					}
				}
				else {
					layer.visual->SetContent(layer.surface.Get());
				}
				previous = layer.visual;
			}
			if (commitVisuals && state.dcompDevice) {
				state.dcompDevice->Commit();
			}
			return true;
		}

		inline void ResizeSwapChain(WindowState& state) {
			if (!state.swapChain) {
				return;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const UINT width = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			const UINT height = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			DiscardTargets(state);
			if (SUCCEEDED(state.swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
				state.dpiScale = QueryDpiScale(state.hwnd);
			}
			// 涓嶅湪杩欓噷鎻愪氦锛氭柊琛ㄩ潰杩樻槸绌虹殑锛屾彁浜ゅ嚭鍘诲氨鏄竴甯ч粦銆?
			// 璁╅殢鍚庣殑 RenderFrame 鐢诲畬鍐嶆彁浜わ紙瀹冩湯灏炬湰鏉ュ氨鏈?Commit锛夈€?
			(void)BuildLayers(state, false);
		}

		// 褰撳墠绾跨▼绱 CPU 鏃堕棿锛堟绉掞級銆傜敤 QueryThreadCycleTime锛氬垎杈ㄧ巼楂橈紝
		// 鑰屼笖鍙疮璁?绾跨▼鐪熸鍦ㄨ窇"鐨勫懆鏈燂紝澶╃劧鎶婅绯荤粺鎶㈠崰鐨勬椂闂存帓闄ゅ湪澶栥€?
		inline double ThreadCpuMs() {
			static const double cyclesPerMs = []() -> double {
				LARGE_INTEGER frequency{};
				QueryPerformanceFrequency(&frequency);
				unsigned long long startCycles = 0;
				unsigned long long endCycles = 0;
				QueryThreadCycleTime(GetCurrentThread(), &startCycles);
				LARGE_INTEGER start{}, now{};
				QueryPerformanceCounter(&start);
				do {
					QueryPerformanceCounter(&now);
				} while (static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart) < 4.0);
				QueryThreadCycleTime(GetCurrentThread(), &endCycles);
				const double elapsedMs = static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
				return (endCycles > startCycles && elapsedMs > 0.0) ? static_cast<double>(endCycles - startCycles) / elapsedMs : 0.0;
			}();
			unsigned long long cycles = 0;
			if (cyclesPerMs <= 0.0 || !QueryThreadCycleTime(GetCurrentThread(), &cycles)) {
				return 0.0;
			}
			return static_cast<double>(cycles) / cyclesPerMs;
		}

		// 鐢讳竴灞傘€傝繑鍥?false 琛ㄧず瑕佷涪寮冪洰鏍囷紙璁惧涓㈠け锛夈€?
		// R52：把 DWM 三键矩形在本层目标上擦成透明（DESTINATION_OUT）。
		// DWM 的 caption 画在交换链/DComp 内容之下；应用在 band 上画的不透明像素会
		// 盖住三键。App 的 System + 扩展帧正式路径把 config.protectDwmCaptionButtons
		// 置 true，这里逐层擦掉三键区，保证三键像素永远可见（band 内容止于三键左边界）。
		inline void EraseProtectedCaptionButtons(ID2D1DeviceContext* context, WindowState& state) {
			if (!context || !state.config.protectDwmCaptionButtons) {
				return;
			}
			const D2D1_RECT_F rect = state.protectedCaptionRect;
			if (rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			if (!state.captionEraseBitmap) {
				const UINT32 opaqueWhite = 0xFFFFFFFFu;
				const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_NONE,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				if (FAILED(context->CreateBitmap(D2D1::SizeU(1, 1), &opaqueWhite, 4, &properties,
					&state.captionEraseBitmap))) {
					return;
				}
			}
			D2D1_MATRIX_3X2_F previous{};
			context->GetTransform(&previous);
			const float width = rect.right - rect.left;
			const float height = rect.bottom - rect.top;
			context->SetTransform(D2D1::Matrix3x2F::Scale(width, height)
				* D2D1::Matrix3x2F::Translation(rect.left, rect.top)
				* previous);
			context->DrawImage(state.captionEraseBitmap.Get(), D2D1::Point2F(0.0f, 0.0f),
				D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f),
				D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
				D2D1_COMPOSITE_MODE_DESTINATION_OUT);
			context->SetTransform(previous);
		}

		inline bool DrawLayer(WindowState& state, LayerState& layer) {
			ID2D1DeviceContext* context = state.d2dContext.Get();
			if (!context) {
				return false;
			}
			ComPtr<IDXGISurface> pendingSurface;
			bool swapChainLayer = layer.spec.surface == UiWindowLayer::Surface::SwapChain;
			POINT offset{ 0, 0 };
			if (swapChainLayer) {
				if (!EnsureSwapChainTarget(state)) {
					return false;
				}
				context->SetTarget(state.swapChainTarget.Get());
			}
			else {
				if (!layer.surface) {
					return true;
				}
				ComPtr<IDXGISurface> dxgiSurface;
				if (FAILED(layer.surface->BeginDraw(nullptr, IID_PPV_ARGS(&dxgiSurface), &offset))) {
					return true;
				}
				pendingSurface = dxgiSurface;
				const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				ComPtr<ID2D1Bitmap1> bitmap;
				if (FAILED(context->CreateBitmapFromDxgiSurface(dxgiSurface.Get(), &props, &bitmap))) {
					(void)layer.surface->EndDraw();
					return true;
				}
				context->SetTarget(bitmap.Get());
			}

			context->SetDpi(96.0f * state.dpiScale, 96.0f * state.dpiScale);
			context->BeginDraw();
			// DComp 杩斿洖鐨?offset 鏄浘闆嗛噷鐨勭墿鐞嗗儚绱犲亸绉伙紝蹇呴』鎸夐€昏緫鍍忕礌骞崇Щ锛?
			// 浜ゆ崲閾惧眰瑕佹樉寮忓浣嶆垚鍗曚綅鐭╅樀锛屽惁鍒欎細缁ф壙涓婁竴涓悎鎴愬眰鐨勫钩绉汇€?
			if (swapChainLayer) {
				context->SetTransform(D2D1::Matrix3x2F::Identity());
			}
			else {
				context->SetTransform(D2D1::Matrix3x2F::Translation(
					static_cast<float>(offset.x) / state.dpiScale,
					static_cast<float>(offset.y) / state.dpiScale));
			}
			if (swapChainLayer) {
				// R19：主题切换要改根背景；钩子由 App 提供（每帧取一次，避免 Config 是 const 快照）。
				context->Clear(state.hooks.clearColor ? state.hooks.clearColor() : state.config.clearColor);
			}
			else {
				context->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
			}
			if (layer.spec.role == UiWindowLayer::Role::Host) {
				// 瀹夸富灞傜殑缁樺埗鍖哄煙鐢?hostBounds 鍐冲畾锛坉emo 浼?VisibleUiBounds锛夈€?
				// 姣忓抚鐜板彇锛氬涓诲竷灞€锛堝崱鐗囦綅缃級浼氶殢绐楀彛灏哄/DPI 鍙樸€?
				D2D1_RECT_F clip = layer.spec.hostBounds ? layer.spec.hostBounds() : layer.bounds;
				const bool clipValid = clip.right > clip.left && clip.bottom > clip.top;
				if (clipValid) {
					context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				}
				if (state.host) {
					state.host->Render(context);
				}
				if (clipValid) {
					context->PopAxisAlignedClip();
				}
			}
			else if (layer.spec.draw) {
				layer.spec.draw(context, layer.bounds);
			}
			// R52：三键区域永远由 DWM 画；本层在 band 里画的不透明像素不许盖住它。
			EraseProtectedCaptionButtons(context, state);
			const double endDrawStartedMs = ThreadCpuMs();
			const HRESULT hr = context->EndDraw();
			context->SetTarget(nullptr);
			if (!swapChainLayer) {
				(void)layer.surface->EndDraw();
			}
			state.lastEndDrawCpuMs += ThreadCpuMs() - endDrawStartedMs;
			if (hr == D2DERR_RECREATE_TARGET) {
				return false;
			}
			return true;
		}

		inline void PublishCaret(WindowState& state) {
			if (!state.host || !state.config.manageTextService) {
				return;
			}
			const ui::ImeCaretRect caret = state.host->ImeCaret();
			const int x = caret.clientX;
			const int y = caret.clientY;
			const int h = (std::max)(1, caret.lineHeight);
			const bool valid = caret.valid;
			const bool changed = x != state.caretX.load(std::memory_order_relaxed)
				|| y != state.caretY.load(std::memory_order_relaxed)
				|| h != state.caretHeight.load(std::memory_order_relaxed)
				|| valid != state.caretValid.load(std::memory_order_relaxed);
			state.caretX.store(x, std::memory_order_relaxed);
			state.caretY.store(y, std::memory_order_relaxed);
			state.caretHeight.store(h, std::memory_order_relaxed);
			state.caretValid.store(valid, std::memory_order_relaxed);
			if (changed) {
				state.caretDirty.store(true, std::memory_order_relaxed);
				PostMessageW(state.hwnd, kSyncCaretMessage, 0, 0);
			}
		}

		// 涓€甯э細鎶婃瘡灞傜敾涓€閬?鈫?Present 鈫?DComp 鎻愪氦銆?
		inline void RenderFrame(WindowState& state) {
			if (!state.host || !state.d2dContext || !state.swapChain || state.layers.empty()) {
				return;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const float logicalWidth = static_cast<float>((std::max)(client.right - client.left, 1L)) / state.dpiScale;
			const float logicalHeight = static_cast<float>((std::max)(client.bottom - client.top, 1L)) / state.dpiScale;

			// R52：本帧 DWM 三键矩形（客户区逻辑坐标）。protectDwmCaptionButtons 由
			// ui::App 的 System+扩展帧正式路径置位；每层画完后擦掉这块，三键永不被盖。
			state.protectedCaptionRect = D2D1::RectF();
			if (state.config.protectDwmCaptionButtons && state.frame.extendIntoClientArea
				&& !state.frame.customCaption) {
				const RECT buttons = dwm::CaptionButtonBounds(state.hwnd);
				RECT windowRect{};
				POINT clientOrigin{ 0, 0 };
				if (buttons.right > buttons.left && buttons.bottom > buttons.top
					&& GetWindowRect(state.hwnd, &windowRect)
					&& ClientToScreen(state.hwnd, &clientOrigin) && state.dpiScale > 0.0f) {
					const float leftPx = static_cast<float>(windowRect.left + buttons.left - clientOrigin.x);
					const float topPx = static_cast<float>(windowRect.top + buttons.top - clientOrigin.y);
					const float rightPx = static_cast<float>(windowRect.left + buttons.right - clientOrigin.x);
					const float bottomPx = static_cast<float>(windowRect.top + buttons.bottom - clientOrigin.y);
					if (rightPx > leftPx && bottomPx > topPx) {
						state.protectedCaptionRect = D2D1::RectF(leftPx / state.dpiScale,
							topPx / state.dpiScale, rightPx / state.dpiScale, bottomPx / state.dpiScale);
					}
				}
			}

			state.d2dContext->SetDpi(96.0f * state.dpiScale, 96.0f * state.dpiScale);
			D2D1_RECT_F viewport = D2D1::RectF(0.0f, 0.0f, logicalWidth, logicalHeight);
			if (state.hooks.hostViewport) {
				const D2D1_RECT_F requested = state.hooks.hostViewport();
				if (requested.right > requested.left && requested.bottom > requested.top) {
					viewport = requested;
				}
			}
			state.host->UpdateViewport(viewport, state.dpiScale);
			if (state.hooks.overlayViewport) {
				const D2D1_RECT_F overlay = state.hooks.overlayViewport();
				if (overlay.right > overlay.left && overlay.bottom > overlay.top) {
					state.host->SetOverlayViewport(overlay);
				}
			}

			// 棰勭儹锛氭妸杩樻病鐢昏繃銆佸洜鑰岃繕娌℃湁鍛戒护鍒楄〃缂撳瓨鐨勭晫闈㈡彁鍓嶅綍涓€閬嶃€傚彧褰曞埗涓?Present銆?
			// 浼樺厛鐢?hooks 閲岀殑棰勭儹閽╁瓙锛堝満鏅笉鏄涓诲瓙绫荤殑鏂?API锛夛紱娌¤鏃跺洖钀藉埌
			// UiHost 鐨勮櫄鍑芥暟璺緞锛堟棫瀹夸富锛宒emo/gallery 杩佺Щ鏈燂級銆備袱鏉¤矾寰勪簰鏂ャ€?
			const bool warmupPending = state.hooks.warmupPending
				? state.hooks.warmupPending()
				: state.host->WarmupPending();
			if (warmupPending) {
				for (int pass = 0; pass < 128; ++pass) {
					const bool more = state.hooks.warmupPass
						? state.hooks.warmupPass()
						: state.host->PrepareWarmupPass();
					if (!more) {
						break;
					}
					for (auto& layer : state.layers) {
						(void)DrawLayer(state, layer);
					}
				}
				if (state.hooks.warmupFinish) {
					state.hooks.warmupFinish();
				}
				else {
					state.host->FinishWarmup();
				}
			}

			const auto drawStartedAt = std::chrono::steady_clock::now();
			state.lastEndDrawCpuMs = 0.0;
			const double cpuStartedMs = ThreadCpuMs();
			bool recreate = false;
			for (auto& layer : state.layers) {
				if (!DrawLayer(state, layer)) {
					recreate = true;
					break;
				}
			}
			const double frameCpuMs = ThreadCpuMs() - cpuStartedMs;
			const auto drawFinishedAt = std::chrono::steady_clock::now();
			const double wallMs = std::chrono::duration<double, std::milli>(drawFinishedAt - drawStartedAt).count();
			// 绗笁鍙傛槸 EndDraw 閭ｄ竴娈电殑瀛愯€楁椂锛屼緵 phases.endDraw 鐢紙R15 鍒よ瑕佺湅瀹冿級銆?
			state.host->ReportFrameDrawTime(wallMs, frameCpuMs, state.lastEndDrawCpuMs);
			// 动画帧尾派发：EndDraw 之后、下一轮消息之前；派发前已完成 track 已摘表，
			// 回调里再 cancel/animate 也不会二次触发（docs/ANIMATION_API.md §3.3）。
			state.host->DispatchAnimationFrameEnd();
			if (recreate) {
				DiscardTargets(state);
				return;
			}

			bool hasSwapChainLayer = false;
			for (const auto& layer : state.layers) {
				if (layer.spec.surface == UiWindowLayer::Surface::SwapChain) {
					hasSwapChainLayer = true;
					break;
				}
			}
			if (hasSwapChainLayer) {
				HRESULT presentResult = S_OK;
				if (state.swapChainComposition) {
					// 鍚堟垚浜ゆ崲閾句笌 demo 鍘熸潵涓€鑷达細涓嶉攣鍨傜洿鍚屾锛圕PU 鍙ｅ緞涓嶅彈褰卞搷锛?
					// 浣嗕繚鎸佸姩鐢诲抚鐜囦竴鑷达級銆?
					presentResult = state.swapChain->Present(0, 0);
				}
				else {
					DXGI_PRESENT_PARAMETERS present{};
					presentResult = state.swapChain->Present1(1, 0, &present);
				}
				if (FAILED(presentResult)) {
					Trace("present: hr=0x{:08X}\n", static_cast<unsigned>(presentResult));
				}
			}
			if (state.dcompDevice) {
				state.dcompDevice->Commit();
			}
			PublishCaret(state);
			if (state.hooks.onAfterPresent) {
				state.hooks.onAfterPresent();
			}
		}

		inline void ApplyCursor(WindowState& state) {
			if (!state.host) {
				SetCursor(LoadCursor(nullptr, IDC_ARROW));
				return;
			}
			LPCWSTR id = IDC_ARROW;
			switch (state.host->CurrentCursor()) {
			case ui::CursorKind::Hand:
				id = IDC_HAND;
				break;
			case ui::CursorKind::IBeam:
				id = IDC_IBEAM;
				break;
			// R33：尺寸调整区域必须换系统光标，否则用户不知道能拖。
			case ui::CursorKind::SizeWE:
				id = IDC_SIZEWE;
				break;
			case ui::CursorKind::SizeNS:
				id = IDC_SIZENS;
				break;
			case ui::CursorKind::SizeNWSE:
				id = IDC_SIZENWSE;
				break;
			case ui::CursorKind::SizeNESW:
				id = IDC_SIZENESW;
				break;
			default:
				break;
			}
			SetCursor(LoadCursor(nullptr, id));
		}

		[[nodiscard]] inline bool AnyPopupOpen(const WindowState& state) {
			return false;  // 寮瑰眰鐨勭疆椤剁敱 UiHost 鑷繁澶勭悊锛涜繖閲屼繚鐣欐寕鐐广€?
		}

		inline void DispatchCommand(WindowState& state, const FrameCommand& command) {
			switch (command.kind) {
			case FrameCommand::Kind::Win32Message:
				if (state.host && command.msg == kMenuCloseMessage) {
					state.host->CloseMenu();
					break;
				}
				if (state.host && command.msg == kMenuOpenMessage) {
					// 鍧愭爣宸茬粡鏄鎴峰尯閫昏緫鍧愭爣锛堢獥鍙ｇ嚎绋嬫寜 DPI 鎹㈢畻杩囷級銆?
					state.host->OpenMenuAt(D2D1::Point2F(
						static_cast<float>(GET_X_LPARAM(command.lParam)),
						static_cast<float>(GET_Y_LPARAM(command.lParam))));
					break;
				}
				if (state.host) {
					if (command.msg == WM_KEYDOWN || command.msg == WM_SYSKEYDOWN) {
						// 閿洏蹇呴』鐪熺殑閫佸埌鎺т欢銆備互鍓嶈繖涓€灞傚皯浜嗚繖涓€姝ワ細鎵撳瓧鑳借繘鍘?
						// 锛圵M_CHAR 璧板彟涓€鏉¤矾锛夛紝浣嗘柟鍚戦敭/Home/End/Delete/PageUp
						// 姘歌繙鍒颁笉浜嗚緭鍏ユ锛岃〃鐜版槸"鍏夋爣涓嶈窡鐫€宸﹀彸绉诲姩"銆?
						// 淇グ閿敤 UI 绾跨▼鎶撳ソ鐨勫揩鐓э紙鏈湴 GetKeyState 鍦ㄨ繖閲屾亽涓?0锛夈€?
						const ui::KeyModifiers modifiers{
							state.ctrlDown.load(std::memory_order_relaxed),
							state.shiftDown.load(std::memory_order_relaxed),
							state.altDown.load(std::memory_order_relaxed) };
						state.host->HandleKeyDown(command.wParam, modifiers);
					}
					state.host->HandleWin32Message(command.hwnd, command.msg, command.wParam, command.lParam);
				}
				// 杩欓噷**涓嶅啀**瀵规瘡鏉℃秷鎭仛 TSF 鏍稿锛氶紶鏍囩Щ鍔?瀹氭椂鍣ㄦ瘡绉掍笂鐧炬潯锛?
				// 姣忔潯閮藉幓鎶㈡覆鏌撶嚎绋嬬殑鏂囨湰閿?+ 姣旂増鏈彿锛屾槸绾补鐨勬姈鍔ㄦ簮銆?
				// 鐪熸鐨勮剰鐢辩紪杈?閫夊尯/甯冨眬鍙樺寲鐨勫叆鍙ｈ嚜宸辩疆浣嶏紙瑙?TextInput锛夈€?
				break;
			case FrameCommand::Kind::Resize:
				state.resizeWidth.store(command.width, std::memory_order_relaxed);
				state.resizeHeight.store(command.height, std::memory_order_relaxed);
				state.resizePending.store(true, std::memory_order_relaxed);
				break;
			case FrameCommand::Kind::Quit:
				state.quitRequested.store(true, std::memory_order_relaxed);
				break;
			}
			if (state.hooks.onCommand) {
				state.hooks.onCommand(command);
			}
		}

		inline void RenderThreadMain() {
			// 1ms timer resolution: WaitOnAddress(16ms) rounds up to ~31ms with the default 15.625ms
			// tick, capping animation at ~32fps. Scoped to the render thread (product scheduling fix).
			fusion::core::ScopedTimerResolution timerResolution;
			Trace("render thread: timerResolution={}\n", timerResolution.Active() ? 1 : 0);
			WindowState& state = State();
			state.running.store(true, std::memory_order_release);

			if (!CreateDeviceResources(state)) {
				Trace("render thread: CreateDeviceResources FAILED\n");
				state.running.store(false, std::memory_order_release);
				return;
			}
			// 鐩爣绐楀彛蹇呴』鍦ㄥ缓浜ゆ崲閾句箣鍓嶅畾涓嬫潵锛氬悎鎴愪氦鎹㈤摼鍜?DComp target 閮界粦瀹冦€?
			state.targetHwnd = state.hwnd;
			if (state.hooks.compositionTarget) {
				const HWND target = state.hooks.compositionTarget(state.hwnd);
				if (target) {
					state.targetHwnd = target;
				}
			}
			// 浜ゆ崲閾句粈涔堟椂鍊欏繀椤绘槸"DComp 瑙嗚鎵胯浇鐨勫悎鎴愪氦鎹㈤摼"锛?
			//   a) 鐩爣鏄瓙绐楀彛锛圕reateSwapChainForHwnd 缁戜笉鍒板瓙绐楀彛涓婏級锛?
			//   b) 鏈?Composition 灞?鈥斺€?閭ｅ氨涓€瀹氫細鎸?DComp 瑙嗚鏍戯紝浜ゆ崲閾惧繀椤?
			//      鍨湪瑙嗚鏍戞渶搴曚笅锛堝熀绾?demo 灏辨槸 mainVisual 鍦ㄦ牴鑺傜偣涓嬶級銆?
			// 鍙湁"娌℃湁鍚堟垚灞傘€佺洰鏍囧氨鏄《灞傜獥鍙?鏃舵墠璧?CreateSwapChainForHwnd锛?
			// 鐢诲粖璧扮殑姝ｆ槸杩欐潯锛堥粯璁ゅ眰閰嶇疆閲屾病鏈?Composition 灞傦級銆?
			bool hasCompositionLayer = false;
			for (const auto& layer : state.config.layers) {
				if (layer.surface == UiWindowLayer::Surface::Composition) {
					hasCompositionLayer = true;
					break;
				}
			}
			state.swapChainComposition = (state.targetHwnd != state.hwnd) || hasCompositionLayer;
			Trace("render thread: target={} top={} compositionSwapChain={}\n",
				static_cast<const void*>(state.targetHwnd), static_cast<const void*>(state.hwnd),
				state.swapChainComposition);
			if (!EnsureSwapChain(state)) {
				Trace("render thread: EnsureSwapChain FAILED\n");
				state.running.store(false, std::memory_order_release);
				return;
			}
			Trace("render thread: device+swapchain ok client={}x{}\n",
				static_cast<int>(state.config.logicalWidth), static_cast<int>(state.config.logicalHeight));
			state.dpiScale = QueryDpiScale(state.hwnd);
			if (!BuildLayers(state)) {
				Trace("render thread: BuildLayers FAILED layers={}\n", state.layers.size());
				state.running.store(false, std::memory_order_release);
				return;
			}
			Trace("render thread: layers={}\n", state.layers.size());
			if (state.hooks.buildHost) {
				// 寮冪敤璺緞锛氬閮ㄥ涓伙紙gallery/demo 杩佺Щ鏈燂級銆侫pp 鎷ユ湁鍦烘櫙鏃朵細鎶?
				// appOwnsScene 缃?true锛屽钩鍙板氨涓嶅啀鎵撹繖鏉″純鐢ㄦ彁绀猴紱M1 鍚庡垹闄ゅ閮ㄥ叆鍙ｃ€?
				if (!state.hooks.appOwnsScene) {
					Trace("platform: external hooks.buildHost (deprecated)\n");
				}
				const ui::GraphicsContext graphics{ state.d2dFactory, state.d2dDevice, state.d2dContext, state.dwriteFactory };
				ui::HostCallbacks callbacks{};
				state.host = state.hooks.buildHost(graphics, std::move(callbacks));
				state.publicHost.store(state.host.get(), std::memory_order_release);
				if (state.host && state.config.manageTextService) {
					// 鐒︾偣鍒囨崲鏃舵妸杈撳叆妗嗕氦缁?TSF 瀛樺偍銆俆SF 鐨勬帴鍙ｅ叏閮ㄦ槸绐楀彛绾跨▼涓撳睘锛?
					// 鎵€浠ヨ繖閲屽彧鎶婃寚閽堝杩涘師瀛愰噺銆佸彂涓€鏉℃秷鎭洖 UI 绾跨▼鍘诲仛鐪熸鐨勭粦瀹氥€?
					state.host->SetTextInputFocusChangedCallback([](ui::detail::TextInput* textInput) {
						WindowState& windowState = State();
						windowState.pendingBind.store(textInput, std::memory_order_release);
						PostMessageW(windowState.hwnd, kTextInputFocusMessage, 0, 0);
					});
				}
				if (state.config.manageTextService) {
					// 瀹夸富灏辩华 -> UI 绾跨▼鍒濆鍖?TSF锛圛nitTextService/AttachTextServiceHost锛夈€?
					PostMessageW(state.hwnd, kHostReadyMessage, 0, 0);
				}
			}
			if (state.host) {
				// 瀹夸富鍦?UI 绾跨▼鐩存帴鏀瑰満鏅椂瑕佽兘鍙啋娓叉煋绾跨▼銆傚仠甯ф椂娓叉煋绾跨▼
				// 鐫″湪 HybridWait(INFINITE) 涓婏紝鍙爣鑴忎笉鍙戦€氱煡鐨勮瘽锛屾柊椤?鏂板竷灞€
				// 瑕佺瓑涓嬩竴娆¤緭鍏ユ墠琚敾鍑烘潵銆?
				state.host->SetFrameRequestCallback([] {
					WindowState& windowState = State();
					windowState.redrawRequested.store(true, std::memory_order_relaxed);
					windowState.wake.Notify();
				});
			}
			Trace("render thread: host={}\n", state.host ? "ok" : "null");
			state.deviceReady.store(true, std::memory_order_release);

			for (;;) {
				// 蹇呴』鍏堝彇搴忓彿鍐嶅共娲伙細骞叉椿鏈熼棿鍒拌揪鐨?Notify 浼氭妸搴忓彿鎺ㄩ珮锛?
				// 涓嬮潰鐨?HybridWait(signal) 绔嬪埢杩斿洖銆傚弽杩囨潵锛堝共瀹屾椿鍐嶅彇搴忓彿锛?
				// 浼氭妸"骞叉椿鏈熼棿"鐨勫敜閱掓姌杩涙柊搴忓彿閲岋紝绛夊緟鑰呬互涓烘病鏈夋柊閫氱煡锛?
				// 鍛戒护灏辫汉鍦ㄩ槦鍒楅噷娌′汉娲惧彂鈥斺€斿仠甯у悗鎸?Tab 浼氬崱婊℃暣涓秴鏃剁獥鍙ｃ€?
				const LONG signal = state.wake.Capture();
				FrameCommand command;
				bool received = false;
				while (state.commands.pop(command)) {
					received = true;
					DispatchCommand(state, command);
				}
				if (state.quitRequested.load(std::memory_order_relaxed)) {
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render quit at loop top\n");
					}
					break;
				}
				// 娉ㄦ剰锛歟xchange 涔嬪悗鍐嶈 resizePending 涓€瀹氭槸 false锛屾墍浠ュ繀椤绘妸
				// "杩欎竴杞垰鍋氳繃 resize" 鍗曠嫭璁颁笅鏉ュ杺缁?shouldDraw 鈥斺€?鍚﹀垯浜ゆ崲閾?
				// ResizeBuffers 浜嗗嵈涓嶇敾涓?Present锛岀獥鍙ｉ湶鍑洪噸瀹氬悜琛ㄩ潰灏辨槸缂╂斁闂儊銆?
				const bool resizedThisPass = state.resizePending.exchange(false, std::memory_order_relaxed);
				const auto frameStartedAt = std::chrono::steady_clock::now();
				if (resizedThisPass) {
					ResizeSwapChain(state);
					(void)received;
				}
				// 动画红线：整帧（onFrame / wantsFrame / Render / onAfterPresent）都必须
				// 挂在**本宿主**的 runtime 上。缺这层作用域时，帧回调里（以及由它派生的
				// 任何模块/消费端 TU）调 ui::animate/transition/facade.animate 会回退到
				// 从未 Bind 的进程级 AnimationRuntime::Instance()：Submit 因 bindToken==0
				// 被静默丢弃，宿主既不 Pump 也不出帧，表现为"所有动画 API 都不动"。
				// 每个窗口一个渲染线程、一个宿主，所以这一帧的作用域就是本线程的当前 runtime。
				::ui::AnimationRuntime::ScopedCurrentRuntime frameRuntimeScope(
					state.host ? &state.host->AnimationRuntimeRef() : nullptr);
				if (state.host && state.hooks.onFrame) {
					state.hooks.onFrame(*state.host);
				}
				const bool wantsTick = state.hooks.wantsFrame && state.hooks.wantsFrame();
				const bool animating = (state.host && state.host->NeedsContinuousRedraw()) || wantsTick;
				const bool shouldDraw = animating || resizedThisPass
					|| state.redrawRequested.exchange(false, std::memory_order_relaxed)
					|| state.resizePending.load(std::memory_order_relaxed);
				Trace("loop: animating={} redraw={} resize={} host={}\n", animating,
					static_cast<bool>(state.redrawRequested.load(std::memory_order_relaxed)),
					static_cast<bool>(state.resizePending.load(std::memory_order_relaxed)),
					state.host ? "ok" : "null");
				if (shouldDraw) {
					RenderFrame(state);
				}
				if (resizedThisPass) {
					// 鏂板昂瀵哥殑绗竴甯у凡缁?Present锛屾斁琛屽湪 WM_NCCALCSIZE 閲岀瓑寰呯殑 UI 绾跨▼銆?
					state.resizeDone.Notify();
					// R30锛欴WM 鍙湪灏戞暟浜嬩欢涓婇噸绠楁墿灞曞抚锛岀缉鏀惧悗蹇呴』绛夋柊甯т笂灞忓啀閲嶈涓€娆★紝
					// 鍚﹀垯 caption 涓夐敭浼氭部鐢ㄦ棫鍑犱綍鏁村潡娑堝け锛堜互鍓嶆槸 demo 鑷繁鎶曟秷鎭仛锛夈€?
					if (state.frame.extendIntoClientArea) {
						PostMessageW(state.hwnd, dwm::kApplyFrameMessage, 0, 0);
					}
				}
				// 搴忓彿宸茬粡鍦ㄥ惊鐜《閮ㄥ彇杩囷細骞叉椿鏈熼棿鏉ョ殑閫氱煡涓€瀹氭瘮瀹冩柊锛?
				// HybridWait 涓嶄細婕忔帀锛屼篃灏变笉浼氭案涔呯潯姝汇€?
				if (state.quitRequested.load(std::memory_order_acquire)) {
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render quit before wait\n");
					}
					break;
				}
				// 鐫″涔呯粺涓€鍦ㄨ繖閲岀畻锛屼笁妗ｏ細
				//   1. 鏈変汉瑕?鐜板湪灏辩敾"锛堣剰鍖?/ 琛ラ棿鍦ㄨ窇 / 鑷姤瑕佸抚锛夆啋 鎸?16ms 甯ч棿闅旓紱
				//   2. 鍚﹀垯鐫″埌鏈€杩戠殑"鍒扮偣浜嬩欢"锛坈aret 涓嬩竴娆＄炕杞€佸欢鏃跺姩浣滐級锛?
				//   3. 閮芥病鏈夋墠鐪熺潯姝伙紙INFINITE锛夈€?
				// 杩欓噷绛夌殑鏄?WaitOnAddress锛氳緭鍏ヤ笌鍦烘櫙鏀瑰姩甯︽潵鐨?Notify 閮戒細绔嬪埢鍞ら啋锛?
				// 鎵€浠ョ潯澶氫箙涓庤緭鍏ュ搷搴旀€ф棤鍏筹紝鍙奖鍝?娌′汉鍙啋鏃跺涔呭厹搴曢啋鏉ヤ竴娆?銆?
				// animating 鍦ㄧ敾涔嬪墠宸茬粡绠楄繃涓€娆★紝杩欓噷鐩存帴澶嶇敤锛歂eedsContinuousRedraw()
				// 鏄?O(缁勪欢鏁? 鐨勮櫄璋冪敤鎵弿锛屾瘡杞惊鐜彧璇ュ仛涓€娆★紙鍘熸潵杩欓噷鏄袱娆★級銆?
				const bool needsFrames = animating;
				int waitSpinUs = 1500;
				DWORD waitTimeoutMs = INFINITE;
				if (needsFrames) {
					waitSpinUs = 500;
					// 帧间隔按"帧首→帧首"算：等待 = 16ms 预算 - 本帧已花时间。
					// 直接等 16ms 会把每帧拉成 16.7+render（实测 19-21ms，p99 超 20ms）。
					const auto spentUs = std::chrono::duration_cast<std::chrono::microseconds>(
						std::chrono::steady_clock::now() - frameStartedAt).count();
					const long remainingMs = (std::max)(1L, 16L - static_cast<long>(spentUs / 1000));
					waitTimeoutMs = static_cast<DWORD>(remainingMs);
				}
				else if (state.host) {
					if (const auto deadline = state.host->NextScheduledFrame()) {
						const auto now = std::chrono::steady_clock::now();
						const auto delta = deadline > now ? *deadline - now : std::chrono::steady_clock::duration::zero();
						const auto deltaUs = std::chrono::duration_cast<std::chrono::microseconds>(delta).count();
						// 1ms 璧锋锛堝凡缁忚繃鐐瑰氨绔嬪埢閱掞級锛?000ms 灏侀《锛堢畻閿欎篃涓嶈嚦浜庣潯姝伙級銆?
						waitSpinUs = 200;
						waitTimeoutMs = static_cast<DWORD>((std::clamp)(deltaUs / 1000, 1LL, 1000LL));
					}
				}
				// Animating frames: Notify() from this frame's own property setters is already reflected in
				// the captured signal. Waiting on the top-of-loop signal would swallow the wait every frame and
				// spin a layout animation at ~1000fps; use the signal captured at wait time instead. Idle frames
				// keep the top-of-loop signal so external notifications during work are not lost.
				const LONG waitSignal = needsFrames ? state.wake.Capture() : signal;
				state.wake.HybridWait(waitSignal, waitSpinUs, waitTimeoutMs);
			}

			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown enter\n");
			}
			if (state.hooks.onShutdown) {
				state.hooks.onShutdown();
			}
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown after hook\n");
			}
			state.publicHost.store(nullptr, std::memory_order_release);
			// P0-2: the frame-request callback may still be in flight (Unbind only
			// waits 2ms). Destroying the host here would be a use-after-free, so
			// move it to pendingHosts and reap once in-flight reaches zero.
			if (state.host) {
				const bool safe = state.host->Shutdown();
				if (!safe) {
					state.pendingHosts.push_back(std::move(state.host));
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render shutdown deferred_destroy=1 inFlight\n");
					}
				}
				else {
					// 动画无 in-flight：此刻仍在渲染线程上，host 与设备/场景都有效，
					// 直接销毁是安全点；留给进程退出会泄漏整棵场景（Debug CRT 会报）。
					state.host.reset();
				}
			}
			// R31：每个宿主一个 runtime，in-flight 必须问**该宿主自己的** runtime。
			// 问进程级 Instance() 恒为 0，会在回调还在飞时提前销毁宿主（UAF）；
			// 也正因如此 P0-2 的 deferred_destroy 注入必须落到宿主 runtime 上。
			for (int attempt = 0; attempt < 50 && !state.pendingHosts.empty(); ++attempt) {
				bool anyInFlight = false;
				for (const auto& host : state.pendingHosts) {
					if (host && host->AnimationRuntimeRef().FrameRequestInFlight()) {
						anyInFlight = true;
						break;
					}
				}
				if (!anyInFlight) {
					state.pendingHosts.clear();
					break;
				}
				Sleep(1);
			}
			if (!state.pendingHosts.empty()) {
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "render shutdown deferred_destroy_pending=1\n");
				}
			}
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown after host reset\n");
			}
			state.running.store(false, std::memory_order_release);
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown leave\n");
			}
		}

		inline bool ShouldForwardToHost(UINT msg);

		// R30锛氬簲鐢ㄧ獥鍙ｈ繃绋嬪悆鎺?WM_ACTIVATE/WM_DPICHANGED 鏃讹紝骞冲彴浠嶈鍦?
		// 瀹冭繑鍥炰箣鍚庣淮鎶ゆ墿灞曞抚锛坉emo 鐨勮嚜缁樻爣棰樻爮渚濊禆杩欎竴姝ワ紝椤哄簭涓庡熀绾夸竴鑷达細
		// 鍏堣瀹?SetWindowPos(FRAMECHANGED)锛屽啀鐢卞钩鍙伴噸璁?DWM 杈硅窛锛夈€?
		inline void MaintainFrameAfterApp(HWND hwnd, UINT msg) {
			auto& state = State();
			if (!state.frame.extendIntoClientArea) {
				return;
			}
			if (msg == WM_DPICHANGED) {
				state.dpiScale = QueryDpiScale(hwnd);
			}
			else if (msg != WM_ACTIVATE && msg != WM_ACTIVATEAPP && msg != WM_NCACTIVATE) {
				return;
			}
			dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
		}

		// R51：扩展帧把 caption 并进客户区后，指针从 DWM 三键直接进入客户区时
		// user32 不会产生任何 band 的 WM_NCMOUSEMOVE，DWM 的 hot 状态失去驱动，
		// 淡出会卡在高亮（实测 800ms 仍是 #C42B1C）。补一条落在 caption band
		// 中间空白处的默认 NC move，让 DWM 把淡出播完；坐标必须避开窗口边框
		// （y 取 band 中线）和 App 图标（x 取客户区中线），否则 DWM 不认。
		inline void DriveDwmCaptionLeave(WindowState& state, HWND hwnd) {
			if (hwnd == nullptr) {
				return;
			}
			POINT origin{ 0, 0 };
			ClientToScreen(hwnd, &origin);
			RECT client{};
			GetClientRect(hwnd, &client);
			const int captionPx = dwm::StandardCaptionHeight(hwnd);
			const LONG x = origin.x + (std::max)(client.right / 2, 8L);
			const LONG y = origin.y + (captionPx > 1 ? captionPx / 2 : 1);
			const LPARAM bandPoint = MAKELPARAM(x, y);
			// 走完整的默认 NC 处理路径（本窗口过程 → DwmDefWindowProc 应答
			// HTCAPTION → DefWindowProc 的 hot-track）。这是唯一能驱动 DWM
			// 清掉三键 hot 并播完淡出的路径；直接调 DefWindowProc 不够。
			// R47：这条消息是**平台合成**的，不能当成"指针还在 band 里"告诉宿主，
			// 否则 band 会被推回菜单态，标题/菜单交叉淡入淡出停在中间态。
			const bool previousSuppress = state.suppressHostBandInput;
			state.suppressHostBandInput = true;
			SendMessageW(hwnd, WM_NCMOUSEMOVE, 0, bandPoint);
			state.suppressHostBandInput = previousSuppress;
		}

		inline LRESULT CALLBACK UiWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			WindowState& state = State();

			// R51 诊断：WM_MOUSEMOVE 到达时间戳/坐标/hover 状态（FUSION_NC_TRACE 开启时才写）。
			if (msg == WM_MOUSEMOVE) {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} WM_MOUSEMOVE pt=({},{}) ncHover={}\n",
						GetTickCount64(), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
						state.ncButtonHovered);
				}
			}

			// 閿洏淇グ閿繀椤诲湪**杩欎釜绾跨▼**鍙栵細娓叉煋绾跨▼娌℃湁杈撳叆闃熷垪锛孏etKeyState 涓€寰?0銆?
			// 鑰屼笖涓嶈兘鍙俊 GetKeyState 鈥斺€?娴嬭瘯/娉ㄥ叆鐨勬寜閿紙PostMessage/SendInput 鐨?
			// 閮ㄥ垎璺緞锛変笉浼氭敼绾跨▼閿姸鎬侊紝Ctrl+Z 浼氭暣娈靛け鏁堬紱鎵€浠ヨ嚜宸辨寜 keydown/up 璁拌处銆?
			if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
				if (wParam == VK_CONTROL) state.ctrlDown.store(true, std::memory_order_relaxed);
				else if (wParam == VK_SHIFT) state.shiftDown.store(true, std::memory_order_relaxed);
				else if (wParam == VK_MENU) state.altDown.store(true, std::memory_order_relaxed);
				else {
					// 鍙仛"鎴?锛氭敞鍏ョ殑 Ctrl 娌℃湁鐪熷疄閿姸鎬侊紝鐩存帴瑕嗙洊浼氭妸瀹冩摝鎺夛紝
					// 琛ㄧ幇灏辨槸 Ctrl+Z 姘歌繙鏀跺埌 ctrl=0銆?
					state.ctrlDown.store(state.ctrlDown.load(std::memory_order_relaxed) || (GetKeyState(VK_CONTROL) & 0x8000) != 0, std::memory_order_relaxed);
					state.shiftDown.store(state.shiftDown.load(std::memory_order_relaxed) || (GetKeyState(VK_SHIFT) & 0x8000) != 0, std::memory_order_relaxed);
					state.altDown.store(state.altDown.load(std::memory_order_relaxed) || (GetKeyState(VK_MENU) & 0x8000) != 0, std::memory_order_relaxed);
				}
			}
			else if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
				if (wParam == VK_CONTROL) state.ctrlDown.store(false, std::memory_order_relaxed);
				else if (wParam == VK_SHIFT) state.shiftDown.store(false, std::memory_order_relaxed);
				else if (wParam == VK_MENU) state.altDown.store(false, std::memory_order_relaxed);
			}

			// R37.1锛歜and 鍐呮寜涓嬪悗鐢卞钩鍙拌嚜宸辨崟鑾枫€傜Щ鍔ㄨ秴杩?3 DIP 鎵嶆妸娑堟伅浜ょ粰
			// DefWindowProc 鐨勭郴缁熺Щ鍔ㄥ惊鐜紱鍘熷湴鏉惧紑鍒欐墦寮€鎸変笅鐨勮彍鍗曢」銆?
			if (state.captionPressCaptured && msg == WM_MOUSEMOVE) {
				const POINT clientPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const int tolerance = static_cast<int>(3.0f * dpi);
				if (std::abs(clientPt.x - state.captionPressClient.x) > tolerance
					|| std::abs(clientPt.y - state.captionPressClient.y) > tolerance) {
					state.captionPressCaptured = false;
					state.captionPressMoved = true;
					{
						FrameCommand closeCommand;
						closeCommand.kind = FrameCommand::Kind::Win32Message;
						closeCommand.hwnd = hwnd;
						closeCommand.msg = kMenuCloseMessage;
						closeCommand.wParam = 0;
						closeCommand.lParam = 0;
						state.commands.push(closeCommand);
						state.wake.Notify();
					}
					ReleaseCapture();
					POINT screen = state.captionPressClient;
					ClientToScreen(hwnd, &screen);
					state.captionSystemMove = true;
					SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(screen.x, screen.y));
					return 0;
				}
				return 0;
			}
			if (state.captionPressCaptured && msg == WM_LBUTTONUP) {
				state.captionPressCaptured = false;
				ReleaseCapture();
				if (!state.captionPressMoved) {
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				return 0;
			}
			// R13锛氫笁閿寜涓嬫椂骞冲彴鑷繁 SetCapture锛涗箣鍚庣殑鎶捣浼氫互**瀹㈡埛鍖?*
			// WM_LBUTTONUP 鍒拌揪锛堟崟鑾蜂細鎶婇潪瀹㈡埛鍖鸿緭鍏ュ彉鎴愬鎴峰尯娑堟伅锛夈€傝繖閲屽繀椤?
			// 閲婃斁鎹曡幏锛屽惁鍒欑獥鍙ｄ竴鐩存寔鏈夐紶鏍囷紝鍚庣画鐐瑰嚮涓嶅啀缁忚繃 NCHITTEST锛?
			// 鏍囬鏍忕殑 HT* 鍛戒腑涓庡浘鏍囩郴缁熻彍鍗曞叏閮ㄥけ鏁堛€?
			if (state.ncButtonPressed && (msg == WM_LBUTTONUP || msg == WM_CAPTURECHANGED)) {
				state.ncButtonPressed = false;
				if (GetCapture() == hwnd) {
					ReleaseCapture();
				}
			}

			// R51：扩展帧把 caption 并进客户区后，指针从 DWM 三键**直接进入客户区**时
			// user32 不会产生 band 的 WM_NCMOUSEMOVE，DWM 的 hot 状态失去驱动，
			// 淡出会卡在高亮。这里在应用 hook 之前拦住客户区 WM_MOUSEMOVE：
			// 补一条真正的 WM_NCMOUSELEAVE + 强制重画 NC 框架（合成 NC move 已被
			// 用户录屏证明 DWM 不认），并通知宿主收掉 band hover；只此一处，
			// 不碰三键像素。
			if (msg == WM_MOUSEMOVE && state.ncButtonHovered && !state.frame.customCaption) {
				state.ncButtonHovered = false;
				QueueHostInput(state, hwnd, WM_MOUSELEAVE, 0, 0);
				// R51：合成 WM_NCMOUSEMOVE 骗不过 DWM（用户逐帧录屏：离开按钮后 600ms
				// 仍是整块红）。这里补一条**真正的** WM_NCMOUSELEAVE 交给 DefWindowProc
				// （DWM 只认这条离开事件），再强制重画非客户区框架，让三键立刻以常态绘制。
				SendMessageW(hwnd, WM_NCMOUSELEAVE, 0, 0);
				// 合成一条落在 caption band 的默认 NC move：DWM 的三键 hot 只有经过
				// DefWindowProc 的 NC tracking 才会清（实测 NCLEAVE/SWP_FRAMECHANGED/RDW 单独都不行）。
				// band 修正后这条路径在"连续下移"时才会真正执行（此前被假 caption 条清掉 hover）。
				DriveDwmCaptionLeave(state, hwnd);
				RedrawWindow(hwnd, nullptr, nullptr,
					RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW);
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} client enter while ncHovered -> NCLEAVE+DRIVE+RDW\n",
						GetTickCount64());
				}
			}

			// 0) 搴旂敤浼樺厛锛氭暣濂楄嚜瀹剁獥鍙ｈ繃绋嬫寕鍦ㄨ繖閲屻€傝繑鍥?true 琛ㄧず瀹冨凡缁忕粰鍑虹瓟妗堬紝
			//    灞傝繛鑷繁鐨勯€昏緫閮戒笉鍐嶈蛋锛坉emo 鐨勬爣棰樻爮鎷栧姩/杈规缂╂斁/鍘熺敓鑿滃崟閮藉湪閭ｏ級銆?
			if (state.hooks.windowProc) {
				LRESULT result = 0;
				if (state.hooks.windowProc(hwnd, msg, wParam, lParam, result)) {
					MaintainFrameAfterApp(hwnd, msg);
					return result;
				}
			}

			// 1) 搴旂敤鑷繁鐨勫悓姝ラ挬瀛愶紙绐楀彛绾跨▼锛屼笉纰?UiHost锛夈€?
			if (state.hooks.onSyncMessage) {
				LRESULT result = 0;
				if (state.hooks.onSyncMessage(hwnd, msg, wParam, lParam, result)) {
					return result;
				}
			}
			if (state.hooks.onMessage && state.hooks.onMessage(hwnd, msg, wParam, lParam)) {
				return 0;
			}

			switch (msg) {
			case WM_NCCALCSIZE:
				// 鑷粯鏍囬鏍忥細瀹㈡埛鍖烘寜缂╂斁杈规鍐呯缉锛岄《閮ㄤ繚鐣欑粰鑷粯鏍囬鏍忋€?
				// 搴旂敤鑷繁鐨?windowProc/onSyncMessage 鍏堣窇锛坉emo 鍦ㄩ噷闈㈠仛 resize 鎻℃墜锛夛紱
				// 鍙湁娌′汉澶勭悊鏃舵墠璧拌繖鏉￠€氱敤瀹炵幇銆?
				// 鎵╁睍甯э紙System 涓嬫妸 caption 甯﹀苟杩涘鎴峰尯锛夊悓鏍疯淇濈暀椤堕儴锛?
				// 瀹㈡埛鍖哄師鐐瑰繀椤讳粛鍦ㄧ獥鍙ｉ《杈癸紝鍚﹀垯 caption/鑿滃崟甯︿細鏁翠綋涓嬬Щ銆?
				if (wParam && state.frame.customCaption) {
					auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
					// R13.6锛欶rameless 涓嬪幓鎺夋爣鍑嗘爣棰樻爮锛屼絾宸?鍙?涓嬩繚鐣欑郴缁熺缉鏀捐竟妗嗭細
					// DWM 鐨勯槾褰便€佸渾瑙掍笌缂╂斁鍔ㄧ敾灏辨寕鍦ㄨ繖鍦堜笂銆傞《閮ㄦ暣鏉″苟杩涘鎴峰尯锛?
					// 瀹㈡埛鍖哄師鐐逛粛鍦ㄧ獥鍙ｉ《杈癸紙鑷粯鏍囬鏍忎粠 y=0 寮€濮嬶級銆?
					// 榛戣壊 hack 鍦?frameless 涓嬩笉瑁咃紙瑙?dwm.hpp InstallBlackHack锛夛紝
					// 杩欏湀鐢?DWM 涓婚缁樺埗锛屼笉浼氬彉鎴愰粦杈广€?
					if (IsZoomed(hwnd)) {
						MONITORINFO monitor{ sizeof(MONITORINFO) };
						if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
							params->rgrc[0] = monitor.rcWork;
							return 0;
						}
					}
					const UINT dpi = GetDpiForWindow(hwnd);
					const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					params->rgrc[0].left += frameX;
					params->rgrc[0].right -= frameX;
					params->rgrc[0].bottom -= frameY;
					return 0;
				}
				if (wParam && state.frame.extendIntoClientArea) {
					// System + 鎵╁睍甯э紙demo锛夛細淇濈暀鍘熸潵鐨勫乏/鍙?涓嬬缉鏀捐竟妗嗭紝
					// 椤堕儴鏁存潯骞惰繘瀹㈡埛鍖虹粰鑿滃崟甯︺€?
					auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
					const UINT dpi = GetDpiForWindow(hwnd);
					const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					params->rgrc[0].left += frameX;
					params->rgrc[0].right -= frameX;
					params->rgrc[0].bottom -= frameY;
					return 0;
				}
				break;
			case WM_NCHITTEST: {
				// 瀹㈡埛鍖鸿鐩栦簡鏍囬鏍忥紙extend 鎴栬嚜缁橈級鏃舵墠杞埌骞冲彴鍥炵瓟锛?
				// 鏅€?System 绐楀彛鍘熸牱浜ょ粰 DefWindowProc銆?
				if (!state.frame.customCaption && !state.frame.extendIntoClientArea) {
					break;
				}
				POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &pt);
				RECT client{};
				GetClientRect(hwnd, &client);
				// 搴旂敤浼樺厛锛氳彍鍗曟潯鐑尯銆佹爣棰樻爮鎷栧姩甯︼紙demo 鐨勭鏈夊嚑浣曪級銆?
				// R14锛歋ystem锛堥潪 Frameless锛夊厛鐢卞钩鍙板垽瀹氫笁閿?鏍囬甯?杈规 鈥斺€?
				// DWM 涓夐敭鐐瑰嚮蹇呴』杩斿洖 HTMINBUTTON/HTMAXBUTTON/HTCLOSE锛?
				// 鍚﹀垯浼氳 band 鐨?HTCAPTION 鍚冩垚鎷栨嫿銆傝彍鍗曞懡涓尯浼樺厛璧板満鏅懡涓€?
				if (!state.frame.customCaption) {
					const float sysDpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const auto& menuBand = state.frame.captionContentRect;
					const float mlx = static_cast<float>(pt.x) / sysDpi;
					const float mly = static_cast<float>(pt.y) / sysDpi;
					const bool inMenuBand = menuBand.right > menuBand.left
						&& mlx >= menuBand.left && mlx < menuBand.right
						&& mly >= menuBand.top && mly < menuBand.bottom;
					// R14锛欴WM 涓夐敭鍖哄煙**姘歌繙**浼樺厛浜庤彍鍗曞懡涓甫 鈥斺€?captionContentRect 鑻ヨ绠楁垚
					// 鏁存潯 band锛坉emo 鏇剧粡濡傛锛夛紝浼氭妸涓夐敭鐨勬偓鍋?鐐瑰嚮鍚冩垚 HTCAPTION锛岃〃鐜颁负
					// "榧犳爣鎮仠娌℃湁浠讳綍楂樹寒銆佺偣鍑讳篃娌″弽搴?銆?
					const UINT sysDpiPx = GetDpiForWindow(hwnd) != 0 ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
					const LONG buttonW = GetSystemMetricsForDpi(SM_CXSIZE, sysDpiPx);
					const LONG buttonsLeftPx = client.right - 3 * buttonW;
					const bool overDwmButtons = buttonW > 0
						&& pt.y < static_cast<LONG>(CaptionBandHeightPx(state, sysDpi))
						&& pt.x >= buttonsLeftPx;
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "t={} hit16 pt=({},{}) cfgCapDip={} scale={} btnW={} buttonsLeft={} inMenu={} overBtns={}\n",
							GetTickCount64(), pt.x, pt.y, state.config.captionHeight, sysDpi, buttonW, buttonsLeftPx, inMenuBand, overDwmButtons);
					}					if (!inMenuBand || overDwmButtons) {
						const LRESULT sysHit = dwm::HitTest(hwnd, state.frame, pt, client, sysDpi,
							CaptionBandHeightPx(state, sysDpi),
							static_cast<int>(state.config.captionButtonsWidth * sysDpi),
							msg, wParam, lParam);
						if (sysHit != -1) {
							return sysHit;
						}
						break;
					}
				}
				if (state.hooks.onHitTest) {
					const LRESULT hit = state.hooks.onHitTest(hwnd, pt, client);
					if (hit != -1) {
						return hit;
					}
				}
				// R13.5锛氬垎鍖哄彧鍐欏湪 platform/dwm.hpp锛坕con/涓夐敭/鏍囬/鍥涜竟鍥涜锛夈€?
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const LRESULT hit = dwm::HitTest(hwnd, state.frame, pt, client, dpi,
					CaptionBandHeightPx(state, dpi),
					static_cast<int>(state.config.captionButtonsWidth * dpi),
					msg, wParam, lParam);
				if (hit != -1) {
					return hit;
				}
				break;
			}
			case dwm::kApplyFrameMessage: {
				// R30 杩愯鏈熸敼 app.frame锛氬睘鎬ц矾寰勫彧鍙戝竷 + 鎶曢€掞紝DWM 璋冪敤钀藉湪杩欓噷銆?
				state.frame = dwm::TakePending();
				// R13锛欶rameless 涓?caption 楂樺害涓?0锛堣皟鐢ㄦ柟娌″～锛夋椂鍦ㄨ繖閲岃ˉ绯荤粺鏍囧噯鍊硷紝
				// 淇濊瘉杩愯鏈熸崲 frame 鍚?NCHITTEST/hover 甯︿笉浼氶€€鍥炰换浣曞啓姝诲父閲忋€?
				if (state.frame.customCaption && state.frame.captionHeightLogical <= 0.0f) {
					state.frame.captionHeightLogical = static_cast<float>(dwm::StandardCaptionHeight(hwnd))
						/ (state.dpiScale > 0.0f ? state.dpiScale : 1.0f);
					state.config.captionHeight = state.frame.captionHeightLogical;
				}
				dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				return 0;
			}
			// R37.1锛氭暣鏉?caption 甯?HTCAPTION銆傝褰曟寜涓嬬偣/绐楀彛璧峰 rect锛涙澗寮€鏃惰嫢娌＄Щ鍔?
			// 涓旀寜鍦?band 鍐咃紝灏辨妸鐐逛氦缁欏涓绘墦寮€瀵瑰簲鑿滃崟椤癸紱绉诲姩杩囧垯涓嶆墦寮€锛堟嫋鍔ㄤ紭鍏堬級銆?
			case WM_NCLBUTTONDOWN:
			case WM_NCLBUTTONDBLCLK: {
				if (msg == WM_NCLBUTTONDOWN && wParam != HTSYSMENU) {
					state.ncSystemMenuArmed = false;
				}
				if (msg == WM_NCLBUTTONDBLCLK) {
					// R13锛氫笁閿湪闈炲鎴峰尯鍛戒腑锛屽弻鍑讳笉閲嶅瑙﹀彂锛堢涓€娆″崟鍑诲凡缁忔墽琛屽姩浣滐級銆?
					if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
						return 0;
					}
					// R40锛氬弻鍑诲悓涓€鑿滃崟椤?= 鍐嶇偣涓€娆★紙toggle锛夛紝涓嶆渶澶у寲锛涚┖鐧?鏍囬
					// 鍙屽嚮浠嶄氦 DefWindowProc锛堟渶澶у寲/杩樺師锛夈€?
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const auto& content = state.frame.captionContentRect;
					const float lx = static_cast<float>(pt.x) / dpi;
					const float ly = static_cast<float>(pt.y) / dpi;
					if (content.right > content.left && lx >= content.left && lx <= content.right
						&& ly >= content.top && ly <= content.bottom) {
						// R46 #2锛氬弻鍑绘槸鏂扮殑涓€娆＄偣鍑伙紝鍏佽瀹冨啀鎶曚竴娆?toggle銆?
						state.captionMenuOpenQueued = false;
						QueueCaptionMenuOpen(hwnd, state, pt);
						return 0;
					}
					break;   // 绌虹櫧/鏍囬锛氫氦 DefWindowProc锛堟渶澶у寲/杩樺師锛?
				}
				if (state.captionSystemMove) {
					state.captionSystemMove = false;
					break;   // 闃堝€煎埌浜嗭細浜?DefWindowProc 璧扮郴缁熺Щ鍔ㄥ惊鐜?
				}
				// R13.4锛欰pp 鍥炬爣鍗曞嚮 = 绯荤粺鑿滃崟锛堢瓑浠?HTSYSMENU 鐨勫師鐢熻涓猴級銆?
				// 杩欓噷鍙?姝﹁"锛岀湡姝?TrackPopupMenu 鏀惧湪 WM_NCLBUTTONUP锛堣涓嬶級銆?
				if (wParam == HTSYSMENU) {
					state.ncSystemMenuArmed = true;
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "nc sysmenu armed pt=({},{})\n",
							GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
					}
					return 0;
				}
				// R13锛氫笁閿紙HTMINBUTTON/HTMAXBUTTON/HTCLOSE锛夌敱 TitleBar 鐨勬帶浠舵墽琛?
				// hover/press 涓?OnClick锛岀獥鍙ｅ姩浣滀粛鏄?app.minimize()/maximize()/close()銆?
				// R14锛歋ystem锛堥潪 Frameless锛夌殑涓夐敭鐢?DWM 鐢汇€佺敱绯荤粺澶勭悊锛屽繀椤讳氦鍥?
				// DefWindowProc锛涗互鍓嶈繖閲屾棤鏉′欢鎶婁笁閿偣鍑昏矾鐢辩粰 TitleBar 鎺т欢锛孲ystem 涓?
				// 鏍规湰娌℃湁杩欎簺鎺т欢锛岀粨鏋滃氨鏄?鐐逛簡娌″弽搴?銆?
				if ((wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE)
					&& !state.frame.customCaption) {
					break;
				}
				if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.ncButtonPressed = true;
					SetCapture(hwnd);
					QueueHostInput(state, hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
					return 0;
				}
				if (wParam == HTCAPTION) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.captionPressClient = pt;
					GetWindowRect(hwnd, &state.captionPressRect);
					state.captionPressMoved = false;
					// R46 #2锛氭柊鐨勪竴娆℃寜涓?鈫?鍏佽鎶曢€掍竴娆¤彍鍗?toggle銆?
					state.captionMenuOpenQueued = false;
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					state.captionPressInBand = pt.y >= 0
						&& static_cast<float>(pt.y) < static_cast<float>(CaptionBandHeightPx(state, dpi));
					if (state.captionPressInBand) {
						state.captionPressCaptured = true;
						SetCapture(hwnd);
						return 0;
					}
				}
				break;   // 浜?DefWindowProc锛氱郴缁熺Щ鍔ㄥ惊鐜?/ 鍙屽嚮鏈€澶у寲
			}
			case WM_NCLBUTTONUP: {
				// R13.4锛氬浘鏍囨寜涓嬪悗鍦ㄦ姮璧锋椂寮圭郴缁熻彍鍗曪紙鍘熺敓 HTSYSMENU 琛屼负锛夈€?
				if (state.ncSystemMenuArmed) {
					state.ncSystemMenuArmed = false;
					HMENU menu = GetSystemMenu(hwnd, FALSE);
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "nc sysmenu up hwnd={} menu={} pt=({},{})\n",
							static_cast<const void*>(hwnd), static_cast<const void*>(menu),
							GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
					}
					if (menu != nullptr) {
						POINT screen{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
						(void)SetForegroundWindow(hwnd);
						const UINT command = TrackPopupMenu(menu,
							TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
							screen.x, screen.y, 0, hwnd, nullptr);
						if (std::ostream* stream = NcTrace()) {
							utils::console(*stream, "nc sysmenu done command={}\n", command);
						}
						if (command != 0) {
							PostMessageW(hwnd, WM_SYSCOMMAND, command, 0);
						}
					}
					return 0;
				}
				// R13锛氫笁閿殑鎶捣閫佸埌鎺т欢锛岀敱鎺т欢鍐冲畾鏄惁瑙﹀彂 OnClick锛堢偣澶栦笉瑙﹀彂锛夈€?
				if (state.ncButtonPressed) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.ncButtonPressed = false;
					ReleaseCapture();
					QueueHostInput(state, hwnd, WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
					return 0;
				}
				// R37.1锛氬師鍦扮偣鍑伙紙鏈Щ鍔級鈫?鎵撳紑鎸変笅鐨勮彍鍗曢」銆傛嫋鍔ㄦ椂 moved=true锛屼笉鎵撳紑銆?
				// R46 #2锛氫笌瀹㈡埛鍖?WM_LBUTTONUP 鍏辩敤鍚屼竴涓幓閲嶆爣蹇楋紝涓€娆℃寜涓嬪彧寮€涓€娆°€?
				if (wParam == HTCAPTION && state.captionPressInBand && !state.captionPressMoved) {
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "nc up band={} moved={}\n", state.captionPressInBand, state.captionPressMoved);
				}
				state.captionPressInBand = false;
				state.captionPressMoved = false;
				break;   // 浜?DefWindowProc
			}
			case WM_MOVING: {
				// R37.1锛氬彧鏈夌獥鍙?rect 鐪熺殑鍔ㄤ簡锛?3 DIP锛夋墠绠楁嫋鍔紱鍘熷湴鐐瑰嚮涔熶細鏀跺埌
				// WM_MOVING锛坮ect 涓嶅彉锛夛紝涓嶈兘鍥犳鍒ゆ垚鎷栧姩銆?
				const auto* proposed = reinterpret_cast<const RECT*>(lParam);
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const int tolerance = static_cast<int>(3.0f * dpi);
				if (proposed != nullptr && (std::abs(proposed->left - state.captionPressRect.left) > tolerance
					|| std::abs(proposed->top - state.captionPressRect.top) > tolerance)) {
					state.captionPressMoved = true;
				}
				break;
			}
			case WM_NCMOUSEMOVE: {
				// R13锛氫笁閿湪闈炲鎴峰尯锛岀郴缁熷彧鍙?WM_NCMOUSEMOVE锛涜浆鎴愬鎴风
				// WM_MOUSEMOVE 璁?TitleBar 鎺т欢璺?hover 娓愬彉锛堜笉鐬彉锛夈€?
				POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &pt);
				RECT client{};
				GetClientRect(hwnd, &client);
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const LRESULT hit = dwm::HitTest(hwnd, state.frame, pt, client, dpi,
					CaptionBandHeightPx(state, dpi),
					static_cast<int>(state.config.captionButtonsWidth * dpi),
					WM_NCHITTEST, 0, lParam);
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} nc move pt=({},{}) hit={} hover={} sys={}\n",
						GetTickCount64(), pt.x, pt.y, static_cast<long long>(hit),
						state.ncButtonHovered, !state.frame.customCaption);
				}
				if (IsCaptionButtonHit(hit)) {
					state.ncButtonHovered = true;
					// R14：System 的三键由系统绘制，悬停高亮必须让 DefWindowProc 走默认
					// NC 处理（它会在 WM_NCMOUSEMOVE 里重绘按钮）；Frameless 才由自绘控件负责。
					if (state.frame.customCaption) {
						TRACKMOUSEEVENT track{};
						track.cbSize = sizeof(track);
						track.dwFlags = TME_LEAVE | TME_NONCLIENT;
						track.hwndTrack = hwnd;
						TrackMouseEvent(&track);
						QueueHostInput(state, hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
						return 0;
					}
					// R51：System 三键的 NC 消息原样交回系统（不吞、不捕获）。
					// 关键：System 下**不能**注册 TME_NONCLIENT。扩展帧把 caption 并进
					// 客户区后 user32 认为指针一直在客户区，TME_NONCLIENT 会在每次
					// WM_NCMOUSEMOVE 后立刻补一条**假的** WM_NCMOUSELEAVE；把它交给
					// DefWindowProc 会让 DWM 在淡入途中反向淡出 → 停在 ~60% 再跳终值。
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				if (state.ncButtonHovered) {
					// 浠庝笁閿Щ鍒版爣棰樺甫/绐楀彛鍏跺畠鍦版柟锛氭竻 hover锛堝惁鍒欓珮浜崱浣忥級銆?
					state.ncButtonHovered = false;
					QueueHostInput(state, hwnd, WM_MOUSELEAVE, 0, 0);
				}
				// R47锛歜and 鐨?鎸囬拡鏄惁杩樺湪甯﹀唴"蹇呴』闈犵郴缁熺绐楅€氱煡鍏滃簳鈥斺€?
				// 鎸囬拡鐩存帴浠?band 绉诲嚭绐楀彛鏃朵笉浼氬啀鏀跺埌 WM_MOUSEMOVE锛岃彍鍗曟€佷細鍗′綇銆?
				TRACKMOUSEEVENT track{};
				track.cbSize = sizeof(track);
				track.dwFlags = TME_LEAVE | TME_NONCLIENT;
				track.hwndTrack = hwnd;
				TrackMouseEvent(&track);
				// band 鏄?HTCAPTION锛屽鎴风鏀朵笉鍒?WM_MOUSEMOVE锛涜繖閲岃ˉ涓€鏉＄粰瀹夸富鍋?hover銆?
				// R44锛氭嫋鎷芥湡闂翠笉杞彂 hover锛岄伩鍏嶈彍鍗曡閲嶆柊鎵撳紑銆?
				if (state.captionPressMoved) {
					break;
				}
				if (hit == HTCAPTION) {
					if (pt.y >= 0 && static_cast<float>(pt.y) < static_cast<float>(CaptionBandHeightPx(state, dpi))) {
						// R47：平台合成的 NC move 只用来驱动 DWM，不是真实指针位置；
						// 回放给宿主会把 band 误判成"指针在带内"，交叉淡入淡出停在中间态。
						if (!state.suppressHostBandInput) {
							QueueHostInput(state, hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
						}
						if (state.frame.customCaption) {
							return 0;
						}
						// R51：System 下 band 的 NC 消息同样原样交回系统。
						return DefWindowProcW(hwnd, msg, wParam, lParam);
					}
				}
				break;
			}
			case WM_EXITSIZEMOVE: {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "nc exitsizemove band={} moved={}\n", state.captionPressInBand, state.captionPressMoved);
				}
				if (state.captionPressInBand && !state.captionPressMoved) {
					// R46 #2锛氳繖鏄涓夋潯浼氬埌杈?鐐瑰嚮"鐨勮矾寰勶紱鍘婚噸鍚庢渶澶氭姇涓€娆°€?
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				state.captionPressInBand = false;
				state.captionPressMoved = false;
				return 0;
			}
			case WM_SIZE: {
				FrameCommand command;
				command.kind = FrameCommand::Kind::Resize;
				command.width = LOWORD(lParam);
				command.height = HIWORD(lParam);
				state.commands.push(command);
				state.redrawRequested.store(true, std::memory_order_relaxed);
				state.wake.Notify();
				// 鎷栬竟缂╂斁鍚?DWM 浼氭部鐢ㄦ棫鐨勬墿灞曞抚鍖哄煙锛堜笁閿暣鍧楁秷澶憋級锛涢噸鏂颁笅鍙戜竴娆°€?
				if (state.frame.extendIntoClientArea) {
					dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				}
				return 0;
			}
			case WM_DPICHANGED: {
				state.dpiScale = detail::QueryDpiScale(hwnd);
				FrameCommand command;
				command.kind = FrameCommand::Kind::Resize;
				RECT client{};
				GetClientRect(hwnd, &client);
				command.width = client.right - client.left;
				command.height = client.bottom - client.top;
				state.commands.push(command);
				state.redrawRequested.store(true, std::memory_order_relaxed);
				state.wake.Notify();
				dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				return 0;
			}
			case kHostReadyMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				// TSF 鏄獥鍙ｇ嚎绋嬩笓灞烇細娓叉煋绾跨▼鍙兘鍙戞秷鎭紝鐪熸鐨勫垵濮嬪寲鍦ㄨ繖閲屽仛銆?
				InitTextService(hwnd);
				(void)AttachTextServiceHost(state.publicHost.load(std::memory_order_acquire));
				// 瀹夸富灏辩华鏃剁獥鍙ｅ彲鑳藉凡缁忚仛鐒︼紙寮€鏈哄嵆鍓嶅彴/鑷鎷夎捣锛夛細
				// 閭ｆ椂 WM_SETFOCUS 鏃╁氨鍒拌繃銆佸涓昏繕涓嶅瓨鍦紝琛ヤ竴娆＄粰瀹冦€?
				if (GetFocus() == hwnd) {
					FocusTextService();
					FrameCommand focusCommand;
					focusCommand.kind = FrameCommand::Kind::Win32Message;
					focusCommand.hwnd = hwnd;
					focusCommand.msg = WM_SETFOCUS;
					state.commands.push(focusCommand);
					state.wake.Notify();
				}
				return 0;
			}
			case kTextInputFocusMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				auto* textInput = state.pendingBind.load(std::memory_order_acquire);
					fusion::platform::detail::TextService::Instance().BindTextInput(textInput);
				const HWND associated = fusion::platform::detail::TextService::Instance().AssociatedWindow();
				if (textInput && associated && fusion::platform::detail::TextService::Instance().ThreadMgr()) {
					ImmAssociateContextEx(associated, nullptr, IACE_DEFAULT);
					fusion::platform::detail::TextService::Instance().Focus();
					NotifyTextServiceSelectionChanged();
					NotifyTextServiceLayoutChanged();
				}
				return 0;
			}
			case WM_SETFOCUS:
				if (state.config.manageTextService) {
					FocusTextService();
				}
				// 鐒︾偣涓嶆槸瀹夸富娑堟伅锛氬熀绾垮湪 WndProc 閲屽鐞嗗畬灏辫繑鍥烇紝骞冲彴鍏滃簳涔熷繀椤?
				// 浜ゅ洖 DefWindowProcW锛屼笉鑳借浆缁欏涓婚槦鍒楀悗 return 0銆?
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_KILLFOCUS:
				if (state.config.manageTextService) {
					BlurTextService();
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case fusion::ui::kWmAppImeGrantQueuedLock: {
				// 鎶?RequestLock 鏃舵帓闃熺殑鏂囨。閿佽ˉ鎺堝嚭鍘伙紙TSF 绾跨▼銆侀攣澶栥€佸垎鎵癸級銆?
				if (auto* store = TextService::Instance().Store()) {
					store->GrantQueuedLock();
				}
				return 0;
			}
			case fusion::ui::kWmAppImeReportHostEdit: {
				// 绐楀彛绾跨▼灏辨槸鍒涘缓 ITfThreadMgr 鐨勭嚎绋嬶細鍦ㄨ繖閲屾牳瀵瑰涓绘敼鍔ㄥ苟鍙戦€氱煡銆?
				if (auto* store = TextService::Instance().Store()) {
					store->RunHostEditSession();
				}
				return 0;
			}
			case kSyncCaretMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				// 绯荤粺鎻掑叆绗︽槸绐楀彛绾跨▼涓撳睘锛氭覆鏌撶嚎绋嬪彧鍙戝竷鍧愭爣锛岃繖閲屽仛绯荤粺璋冪敤銆?
				if (state.caretDirty.exchange(false, std::memory_order_relaxed)) {
					ui::ImeCaretRect caret{};
					caret.clientX = state.caretX.load(std::memory_order_relaxed);
					caret.clientY = state.caretY.load(std::memory_order_relaxed);
					caret.lineHeight = state.caretHeight.load(std::memory_order_relaxed);
					caret.valid = state.caretValid.load(std::memory_order_relaxed);
					SyncImeCaretToSystem(hwnd, caret);
				}
				return 0;
			}
			case WM_PAINT:
				// 涓嶅湪绐楀彛绾跨▼缁樺埗锛氳涓€甯у氨鍞ら啋娓叉煋绾跨▼銆?
				ValidateRect(hwnd, nullptr);
				UiWindowLoop::Instance().RequestRedraw();
				return 0;
			case WM_ERASEBKGND:
				// 榛戣壊 hack 鏀跺彛鍦?platform/dwm.hpp锛氱被鑳屾櫙 + 杩欓噷濉粦锛孌WM 鐨?
				// 閫忔槑涓夐敭鎵嶆湁涓嶉€忔槑搴曘€俤emo 涓嶅啀鑷繁鍒烽甯?WM_PAINT銆?
				return dwm::EraseBackground(hwnd, wParam);
			case WM_SETCURSOR:
				if (LOWORD(lParam) == HTCLIENT) {
					ApplyCursor(state);
					return TRUE;
				}
				// 闈?HTCLIENT 蹇呴』浜ょ粰 DefWindowProcW锛氱郴缁熸寜 HTLEFT/HTTOP...
				// 璁剧疆 IDC_SIZEWE/IDC_SIZENS 绛夊昂瀵稿厜鏍囥€備笉鑳?break 鍚庤蛋
				// ShouldForwardToHost 鐨?`return 0`锛岄偅浼氬悶鎺夎繖鏉＄郴缁熼摼銆?
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_CLOSE: {
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close enter\n");
				}
				const LRESULT closeResult = DefWindowProcW(hwnd, msg, wParam, lParam);
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close leave ret={}\n",
						static_cast<long long>(closeResult));
				}
				return closeResult;
			}
			case WM_ACTIVATE:
			case WM_ACTIVATEAPP:
			case WM_NCACTIVATE:
				// 婵€娲?鍘绘縺娲绘椂 DWM 浼氶噸绠楅潪瀹㈡埛鍖猴紱鎵╁睍甯ч渶瑕佽窡鐫€閲嶆柊涓嬪彂銆?
				if (state.frame.extendIntoClientArea) {
					dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_NCMOUSELEAVE: {
				// R47锛氭寚閽堢寮€闈炲鎴峰尯锛坆and锛夆啋 杞垚瀹夸富璁よ瘑鐨?WM_MOUSELEAVE锛?
				// 璁?MenuBar 鎶?鎸囬拡宸蹭笉鍦ㄥ甫鍐?钀芥垚鏍囬鎬併€備笉鑳戒氦鍥?DefWindowProc锛?
				// 绯荤粺榛樿澶勭悊涓嶄細閫氱煡瀹夸富锛岃彍鍗曟€佷細涓€鐩村崱浣忋€?
				// R13锛氫笁閿?hover 涔熷湪杩欓噷鏀跺熬锛圱ME_NONCLIENT 鍙闈炲鎴峰尯鐢熸晥锛夈€?
				// R51：扩展帧下 user32 会补"假 leave"（指针明明还在三键上）。
				// 此时若交给 DefWindowProc，DWM 会在淡入途中反向淡出 —— 这正是
				// "停在 ~60% 再跳终值"的来源。指针仍命中三键就保持 hover。
				if (!state.frame.customCaption && state.ncButtonHovered) {
					POINT cursor{};
					GetCursorPos(&cursor);
					POINT cursorClient = cursor;
					ScreenToClient(hwnd, &cursorClient);
					RECT client{};
					GetClientRect(hwnd, &client);
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const LRESULT hit = dwm::HitTest(hwnd, state.frame, cursorClient, client, dpi,
						CaptionBandHeightPx(state, dpi),
						static_cast<int>(state.config.captionButtonsWidth * dpi),
						0, 0, 0);
					if (IsCaptionButtonHit(hit)) {
						return DefWindowProcW(hwnd, msg, wParam, lParam);
					}
				}
				// 指针已离开三键（进客户区或直接离开窗口都算）。扩展帧下
				// user32/DWM 不一定能自己收尾，统一补一条 band 的默认
				// NC move，保证淡出开始并播完。
				if (!state.frame.customCaption && state.ncButtonHovered) {
					DriveDwmCaptionLeave(state, hwnd);
				}
				state.ncButtonHovered = false;
				if (std::ostream* stream = NcTrace()) {
					POINT cursor{};
					GetCursorPos(&cursor);
					utils::console(*stream, "t={} nc leave hover->0 sys={} frame={} cursor=({},{})\n",
						GetTickCount64(), !state.frame.customCaption, state.frame.extendIntoClientArea,
						cursor.x, cursor.y);
				}
				FrameCommand command;
				command.kind = FrameCommand::Kind::Win32Message;
				command.hwnd = hwnd;
				command.msg = WM_MOUSELEAVE;
				command.wParam = 0;
				command.lParam = 0;
				state.commands.push(command);
				state.wake.Notify();
				state.redrawRequested.store(true, std::memory_order_relaxed);
				if (!state.frame.customCaption) {
					// R51：System 三键的 WM_NCMOUSELEAVE 必须原样交给系统，
					// 否则 DWM 收不到离开事件，淡出会停在中值/卡在高亮。
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				return 0;
			}
			case WM_NCRBUTTONDOWN:
			case WM_NCRBUTTONUP:
			case WM_NCRBUTTONDBLCLK:
			case WM_NCMBUTTONDOWN:
			case WM_NCMBUTTONUP:
			case WM_NCMBUTTONDBLCLK:
				// 杩欎簺鏄獥鍙?闈炲鎴峰尯璇箟锛屼笉灞炰簬瀹夸富鐨勫鎴峰尯杈撳叆銆?
				// 閽╁瓙涓嶅鐞嗘椂蹇呴』鍘熸牱浜ゅ洖绯荤粺锛屽挨鍏?WM_NCLBUTTONDOWN=
				// HTCLOSE 鐨勯粯璁ゅ鐞嗕細鍙?WM_CLOSE锛沗return 0` 浼氳涓夐敭澶辨晥銆?
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_DESTROY:
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\n");
				}
				// TSF 鐨?ShutDownTextService 蹇呴』璧板湪杩欓噷銆乯oin 涔嬪墠锛歎iHost 褰掓覆鏌?
				// 绾跨▼鎵€鏈夛紝鍏?join 浼氳 TSF 杩樻寔鏈夌殑 store/host 鎸囬拡鎸囧悜宸茬粡鏋愭瀯鐨?
				// 瀹夸富锛圲AF锛夈€俤emo 鑷繁绠?TSF 鏃跺湪 hooks.windowProc 閲屽凡鍏堝叧锛屽眰杩欓噷
				// 鍙礋璐?gallery 鐨?manageTextService=true 璺緞锛岄『搴忎笌鍩虹嚎涓€鑷淬€?
				if (state.config.manageTextService) {
					ShutDownTextService();
				}
				// 蹇呴』鍏堝仠娓叉煋绾跨▼鍐嶈绐楀彛鐪熺殑璧版帀锛氱獥鍙ｄ竴閿€姣侊紝娓叉煋绾跨▼鍐?
				// Present 灏辨槸瀵圭潃宸查噴鏀剧殑 HWND/浜ゆ崲閾惧啓锛屽疄娴嬬洿鎺?0xC0000005銆?
				UiWindowLoop::Instance().Quit();
				state.wake.Notify();
				// 鍏堟妸 WM_QUIT 鏀捐繘绾跨▼闃熷垪锛屽啀 join锛歫oin 姝ｅ父杩斿洖鍚庯紝
				// DispatchMessage 缁撴潫鍗冲彲閫€鍑烘秷鎭惊鐜紝涓嶅啀渚濊禆 join 涔嬪悗
				// 鐨勮鍙ャ€傛敞鎰?PostQuitMessage 涓嶅垏鎹㈢嚎绋嬶紝鑻?join 鐪熸閿侊紝
				// UI 绾跨▼浠嶇劧鍥炰笉鍒?GetMessage锛涗笅闈㈢殑鎺㈤拡鐢ㄤ簬瀹氫綅杩欑鎯呭舰銆?
				PostQuitMessage(0);
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy before join\n");
				}
				if (state.renderThread.joinable()
					&& state.renderThread.get_id() != std::this_thread::get_id()) {
					state.renderThread.join();
				}
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\n");
				}
				return 0;
			default:
				break;
			}

			// 鍏朵綑娑堟伅锛氬彧鏈夊涓荤湡姝ｅ叧蹇冪殑鎵嶆惉缁欐覆鏌撶嚎绋嬶紙瀹冩嫢鏈?UiHost锛?
			// 鍛戒腑/鐒︾偣/鏂囨湰閮藉湪閭ｈ竟瀹屾垚锛夛紱鍏跺畠涓€寰嬩氦鍥炵郴缁熴€?
			// 杩欓噷蹇呴』鏄櫧鍚嶅崟锛氫互鍓嶉偅娈?鍏ㄩ儴鍏ラ槦骞?return 0"浼氭妸 WM_CLOSE銆?
			// 婵€娲汇€佺郴缁熻彍鍗曚箣绫荤殑榛樿澶勭悊涓€璧峰悶鎺夛紝绐楀彛鍏抽兘鍏充笉鎺夈€?
			if (msg == WM_IME_SETCONTEXT) {
				// 涓嶆樉寮忔墦寮€鍊欓€夌獥鏍囧織锛岀郴缁熻緭鍏ユ硶浼氭妸鍊欓€夊垪琛ㄦ姂鍒舵帀
				// 锛堣嚜缁樿緭鍏ユ鏈€甯歌鐨?鍊欓€夋涓嶅脊"灏辨槸杩欎釜锛夈€傛敼鍐欏悗浠嶈浜ゅ洖绯荤粺銆?
				lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;
				lParam |= ISC_SHOWUIALLCANDIDATEWINDOW;
				if (ShouldForwardToHost(msg)) {
					FrameCommand imeCommand;
					imeCommand.kind = FrameCommand::Kind::Win32Message;
					imeCommand.hwnd = hwnd;
					imeCommand.msg = msg;
					imeCommand.wParam = wParam;
					imeCommand.lParam = lParam;
					state.commands.push(imeCommand);
					state.wake.Notify();
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			}
			if (msg == WM_MOUSEMOVE) {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} client move pt=({},{}) ncHover={}\n",
						GetTickCount64(), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
						state.ncButtonHovered);
				}
				// R47锛氭寚閽堜粠瀹㈡埛鍖虹洿鎺ョЩ鍑虹獥鍙ｆ椂涔熻鏀跺埌 WM_MOUSELEAVE锛?
				// 鍚﹀垯鑿滃崟/鎮仠鎬佷細涓€鐩村仠鍦?鎸囬拡杩樺湪"銆?
				TRACKMOUSEEVENT track{};
				track.cbSize = sizeof(track);
				track.dwFlags = TME_LEAVE;
				track.hwndTrack = hwnd;
				TrackMouseEvent(&track);
			}
			if (ShouldForwardToHost(msg)) {
				FrameCommand command;
				command.kind = FrameCommand::Kind::Win32Message;
				command.hwnd = hwnd;
				command.msg = msg;
				command.wParam = wParam;
				command.lParam = lParam;
				state.commands.push(command);
				state.wake.Notify();
				// R48：WM_MOUSEMOVE 不再无条件请求帧——指针只是移动、hover 目标
				// 没变时由宿主（UiHost）在"hover/捕获拖拽/滚动真的变化"时通过
				// frameRequest_ 请求一帧；这里只转发消息，不再假造重绘。
				// 键盘/点击/滚轮/WM_TIMER 必然改状态或需要响应，仍照旧请求帧。
				if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP
					|| msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_MOUSEWHEEL
					|| msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_CHAR || msg == WM_TIMER) {
					state.redrawRequested.store(true, std::memory_order_relaxed);
				}
				// 閿洏涓?IME 涓嶈兘鍚烇細TSF 渚濊禆 DefWindowProcW 鐨勯粯璁ゅ鐞嗭紝
				// 鍚炴帀浼氳杈撳叆娉曞交搴曟敹涓嶅埌鎸夐敭锛堟墦涓嶅嚭瀛椼€佸€欓€夋涓嶅脊锛屼笖涓嶆姤閿欙級銆?
				// 闈炲鎴峰尯/鍏抽棴绫绘秷鎭凡鍦?switch 閲屾樉寮忎氦鍥?DefWindowProcW锛?
				// 涓嶄細杩涘叆杩欎釜瀹㈡埛鍖虹櫧鍚嶅崟銆?
				if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR
					|| msg == WM_SYSKEYDOWN
					|| msg == WM_SYSKEYUP || msg == WM_SYSCHAR || msg == WM_IME_STARTCOMPOSITION
					|| msg == WM_IME_COMPOSITION || msg == WM_IME_ENDCOMPOSITION || msg == WM_IME_NOTIFY) {
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				return 0;
			}
			return DefWindowProcW(hwnd, msg, wParam, lParam);
		}

		// 闇€瑕佹惉缁欐覆鏌撶嚎绋嬬殑鍞竴涓€绫荤獥鍙ｆ秷鎭細瀹㈡埛鍖洪紶鏍囥€侀敭鐩樸€両ME銆佽鏃跺櫒
		// 涓?WM_APP 鑷畾涔夋秷鎭€傞潪瀹㈡埛鍖?鐒︾偣/婵€娲?鍏抽棴/鍏夋爣涓€寰嬪湪 UiWindowProc
		// 閲岃蛋绯荤粺榛樿澶勭悊锛屼笉鑳借繘杩欎釜鐧藉悕鍗曘€?
		inline bool ShouldForwardToHost(UINT msg) {
			switch (msg) {
			case WM_MOUSEMOVE:
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
			case WM_LBUTTONDBLCLK:
			case WM_RBUTTONDOWN:
			case WM_RBUTTONUP:
			case WM_RBUTTONDBLCLK:
			case WM_MBUTTONDOWN:
			case WM_MBUTTONUP:
			case WM_MOUSEWHEEL:
			case WM_MOUSEHWHEEL:
			case WM_MOUSELEAVE:
			case WM_KEYDOWN:
			case WM_KEYUP:
			case WM_CHAR:
			case WM_SYSKEYDOWN:
			case WM_SYSKEYUP:
			case WM_SYSCHAR:
			case WM_TIMER:
			case WM_IME_STARTCOMPOSITION:
			case WM_IME_COMPOSITION:
			case WM_IME_ENDCOMPOSITION:
			case WM_IME_NOTIFY:
			case WM_IME_SETCONTEXT:
				return true;
			default:
				// WM_APP 璧风殑鑷畾涔夋秷鎭細瀹夸富鑷繁鍙戠粰鑷繁鐢紙椤甸潰鍒囨崲銆佸悓姝ヨ姹傜瓑锛夈€?
				return msg >= WM_APP;
			}
		}

	} // namespace detail

	inline UiWindowLoop& UiWindowLoop::Instance() {
		static UiWindowLoop loop;
		return loop;
	}

	inline void UiWindowLoop::PostCommand(FrameCommand command) {
		auto& state = detail::State();
		state.commands.push(command);
		state.wake.Notify();
	}

	inline void UiWindowLoop::RequestRedraw() {
		auto& state = detail::State();
		state.redrawRequested.store(true, std::memory_order_relaxed);
		state.wake.Notify();
	}

	inline void UiWindowLoop::Quit() {
		auto& state = detail::State();
		state.quitRequested.store(true, std::memory_order_release);
		state.wake.Notify();
	}

	inline bool UiWindowLoop::Running() const {
		return detail::State().running.load(std::memory_order_acquire);
	}

	inline LONG UiWindowLoop::CaptureResizeSignal() const {
		return detail::State().resizeDone.Capture();
	}

	inline bool UiWindowLoop::WaitResizeDone(LONG expected, DWORD timeoutMs) {
		auto& state = detail::State();
		// 鎹曡幏鎬佺瓑寰咃細娓叉煋绾跨▼鍦?ResizeSwapChain 涔嬪悗銆丳resent 涔嬪悗 Notify銆?
		// 瓒呮椂涔熻杩斿洖锛岀粷涓嶈兘鎶?UI 绾跨▼姘镐箙鎸備綇锛堝熀绾垮悓鏍锋槸 1500ms 瓒呮椂锛夈€?
		return state.resizeDone.HybridWait(expected, 1500, timeoutMs);
	}

	namespace detail {

		// 寤虹獥 + 璺?onCreated + 璧锋覆鏌撶嚎绋嬶細鍙仛鍒般€岀獥鍙ｅ氨缁€嶏紝涓嶈窇娑堟伅寰幆銆?
		// 绐楀彛鍦ㄥ摢涓嚎绋嬪垱寤猴紝娑堟伅寰幆灏卞繀椤诲湪鍝釜绾跨▼璺戯紙Win32 鐨勭嚎绋嬩翰鍜岋級锛?
		// ui::App 鍦ㄨ皟鐢ㄧ嚎绋嬩笂 Begin锛孯un() 鏃跺啀鍦?*鍚屼竴鏉＄嚎绋?*涓婅窇 RunUiWindowLoop銆?
		// 鎴愬姛杩斿洖绐楀彛鍙ユ焺锛涚被娉ㄥ唽鎴?CreateWindowEx 澶辫触杩斿洖 nullptr銆?
		inline HWND BeginUiWindow(const UiWindowConfig& config, UiWindowHooks hooks) {
			auto& state = State();
			state.config = config;
			state.hooks = std::move(hooks);
			if (state.config.layers.empty()) {
				UiWindowLayer host{};
				host.surface = UiWindowLayer::Surface::SwapChain;
				host.role = UiWindowLayer::Role::Host;
				state.config.layers.push_back(host);
			}

			const HINSTANCE instance = GetModuleHandleW(nullptr);
			WNDCLASSEXW wc{};
			wc.cbSize = sizeof(wc);
			// 涓嶈兘甯?CS_HREDRAW/CS_VREDRAW锛堝熀绾跨獥鍙ｇ被灏辨槸 0锛夛細杩欎袱涓爣蹇楄绯荤粺鍦?
			// 姣忔鏀瑰楂樻椂鎶婃暣涓鎴峰尯鏍囪剰锛屽钩鍙板張鍦?WM_PAINT 閲屽彧 ValidateRect 涓嶉噸缁橈紝
			// 椤堕儴 caption 甯︼紙demo 棣栧抚鍒风殑榛戝簳锛孌WM 闈犲畠鍚堟垚閫忔槑涓夐敭锛夎浣滃簾銆?
			// 缁撴灉灏辨槸鎷栭《杈?鏀瑰昂瀵稿悗 caption 涓夐敭鏁村潡娑堝け锛屼笖 DWM 灞炴€т粛鎶ユ甯搞€?
			// 骞冲彴鐨勫唴瀹归噸缁樼敱 WM_SIZE 鈫?Resize 鍛戒护 鈫?Present 椹卞姩锛屼笉闇€瑕佺被绾ч噸缁樸€?
			wc.style = 0;
			wc.lpfnWndProc = detail::UiWindowProc;
			wc.hInstance = instance;
			wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
			wc.hbrBackground = nullptr;
			wc.lpszClassName = state.config.className;
			if (!RegisterClassExW(&wc)) {
				// R31：同一进程里创建第二个 App/窗口时，窗口类已注册过是正常情况
				//（同一个 UiWindowProc、同一实例），不能当成失败——否则多窗口/多 App
				// 场景会直接 abort（date_picker_test 就踩到了）。
				if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
					return nullptr;
				}
			}

			// 蹇呴』涓?demo 涓€鑷达細Per-Monitor V2銆傚皯浜嗚繖涓€鍙ワ紝杩涚▼鍦?200% 灞忎笂琚?DWM
			// 褰撲綅鍥炬暣浣撴媺浼革紝鏁翠釜鐣岄潰閮戒細绯婏紙鏂囧瓧杈圭紭鍙戣櫄锛屼竴鐪煎氨鑳界湅鍑烘潵锛夈€?
			SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
			state.dpiScale = static_cast<float>(GetDpiForSystem()) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);

			DWORD style = WS_OVERLAPPEDWINDOW;
			if (state.config.customCaption) {
				style = WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
			}
			// 鏈夊瓙绐楀彛锛坉emo 鐨勯潰鏉匡級鏃跺繀椤昏鍓瓙绐楀彛鍖哄煙锛屽惁鍒欑埗绐楀彛涓€鎿﹁儗鏅?
			// 灏变細鐩栧湪瀛愮獥鍙ｄ笂銆傚娌℃湁瀛愮獥鍙ｇ殑绐楀彛鏃犲壇浣滅敤銆?
			if (state.config.clipChildren) {
				style |= WS_CLIPCHILDREN;
			}
			if (!state.config.resizable) {
				style &= ~WS_THICKFRAME;
			}
			const int width = static_cast<int>(static_cast<float>(state.config.logicalWidth) * state.dpiScale);
			const int height = static_cast<int>(static_cast<float>(state.config.logicalHeight) * state.dpiScale);
			RECT rect{ 0, 0, width, height };
			AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());
			// 榛樿鍘绘帀閲嶅畾鍚戜綅鍥撅細绾嚜缁樼獥鍙ｄ笉闇€瑕佸畠銆傞渶瑕佸師鐢熷瓙鎺т欢鐨勭獥鍙ｏ紙demo锛?
			// 鍦?config 閲屽叧鎺夆€斺€斿惁鍒欒€佸紡鎺т欢娌℃湁鍙敾鐨勮〃闈紝鐩存帴涓嶅彲瑙併€?
			const DWORD exStyle = state.config.noRedirectionBitmap ? WS_EX_NOREDIRECTIONBITMAP : 0;
			detail::Trace("create window: exStyle=0x{:08X} noRedirectionBitmap={}\n",
				static_cast<unsigned>(exStyle), state.config.noRedirectionBitmap);
			const HWND hwnd = CreateWindowExW(exStyle, state.config.className, state.config.title, style,
				CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
				nullptr, nullptr, instance, nullptr);
			if (!hwnd) {
				return nullptr;
			}
			state.hwnd = hwnd;
			state.dpiScale = detail::QueryDpiScale(hwnd);
			// R30锛氱獥鍙ｅ瑙傚湪 onCreated 涔嬪墠钀藉湴锛坉emo 鐨?onCreated 瑕佽涓夐敭鐭╁舰锛?
			// 蹇呴』鍦ㄦ墿灞曞抚鐢熸晥涔嬪悗鍐嶆帹缁?GPU锛涜繍琛屾湡鏇存柊璧?kApplyFrameMessage锛夈€?
			state.frame = state.config.frame;
			// R13锛欶rameless 鐨勬爣棰樻爮楂樺害涓嶆槸甯搁噺锛屾寜绯荤粺鏍囧噯 caption 楂樺害锛堢墿鐞嗭級
			// 鎹㈢畻鎴?DIP锛屽啓鍥?frame + config锛圢CHITTEST 鍏滃簳銆丯C hover 甯﹂兘璇诲畠锛夈€?
			if (state.frame.customCaption) {
				const float captionDip = static_cast<float>(dwm::StandardCaptionHeight(hwnd)) / state.dpiScale;
				state.frame.captionHeightLogical = captionDip;
				state.config.captionHeight = captionDip;
				if (state.config.captionButtonsWidth <= 0.0f) {
					// 涓夐敭鎬诲鍚屾牱鎸夌郴缁熷害閲忥紙3 脳 SM_CXSIZE锛夛紝涓嶅啓姝?138銆?
					const int buttonPixels = GetSystemMetricsForDpi(SM_CXSIZE, GetDpiForWindow(hwnd));
					state.config.captionButtonsWidth = static_cast<float>(3 * buttonPixels) / state.dpiScale;
				}
			}
			// 杩愯鏈?kApplyFrameMessage 浼氫粠 pending 妲藉彇鏈€鏂?frame锛涘厛鎶婂畠鎾鎴?
			// 鍒濆鍊硷紝鍚﹀垯骞冲彴鑷繁鍙戠殑"缂╂斁鍚庨噸璁?娑堟伅浼氭妸 frame 娓呮垚鍏ㄩ粯璁ゃ€?
			dwm::detail::Pending().Store(state.frame);
			dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);

			if (state.config.startMaximized) {
				ShowWindow(hwnd, SW_MAXIMIZE);
			}
			else {
				ShowWindow(hwnd, SW_SHOW);
			}
			UpdateWindow(hwnd);

			// 鍏堣搴旂敤鎶婂瓙绐楀彛寤哄嚭鏉ワ紙demo 鐨?DComp 鐩爣灏辨槸鐢诲竷瀛愮獥鍙ｏ級锛?
			// 鍐嶈捣娓叉煋绾跨▼锛氬惁鍒欐覆鏌撶嚎绋嬩細鎷跨潃杩樻病鍒涘缓鐨?HWND 鍘诲缓浜ゆ崲閾俱€?
			if (state.hooks.onCreated) {
				state.hooks.onCreated(hwnd);
			}

			// 娓叉煋绾跨▼瑕佸湪绐楀彛鍙涓斿瓙绐楀彛灏辩华涔嬪悗鍐嶈捣锛歴wapchain 缁戝畾鐨勫鎴峰尯灏哄鎵嶇ǔ瀹氥€?
			state.renderThread = std::thread(RenderThreadMain);
			return hwnd;
		}

		// 鍦ㄥ綋鍓嶇嚎绋嬶紙蹇呴』鏄?BeginUiWindow 鐨勮皟鐢ㄧ嚎绋嬶級涓婅窇娑堟伅寰幆锛?
		// join 娓叉煋绾跨▼鍚庤繑鍥為€€鍑虹爜銆傚彧鑳藉湪 BeginUiWindow 鎴愬姛涔嬪悗璋冪敤銆?
		inline int RunUiWindowLoop() {
		auto& state = State();
		MSG msg{};
		while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}

		state.quitRequested.store(true, std::memory_order_release);
		state.wake.Notify();
		if (state.renderThread.joinable()) {
			state.renderThread.join();
		}
		return static_cast<int>(msg.wParam);
		}

	} // namespace detail

	// 鍏煎鍏ュ彛锛氬缓绐楀悗鍦?*褰撳墠绾跨▼**涓婃妸娑堟伅寰幆璺戝畬銆傛柊浠ｇ爜锛坲i::App锛夌敤
	// detail::BeginUiWindow + detail::RunUiWindowLoop 鎶婁袱娈垫斁鍒板悓涓€鏉＄嚎绋嬬殑涓嶅悓鏃跺埢銆?
	inline int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks) {
		if (!detail::BeginUiWindow(config, std::move(hooks))) {
			return -1;
		}
		return detail::RunUiWindowLoop();
	}

} // namespace fusion::platform

#endif  // FUSION_PLATFORM_UI_WINDOW_HPP
