#include "runtime_text.h"

#include "language_text.h"

#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QStringList>

#include <utility>

namespace vtrpon {
namespace {

// English (exactly as built in the code; %1.. are arguments) -> Japanese.
constexpr std::pair<const char *, const char *> kJapanese[] = {
    // ON AIR / playout
    {"Playlist selection changed the standby clip.", "プレイリストの選択でスタンバイクリップが変わりました。"},
    {"The macro standby clip became unavailable.", "マクロのスタンバイクリップが使えなくなりました。"},
    {"The macro standby clip settings changed.", "マクロのスタンバイクリップの設定が変わりました。"},
    {"A clip currently ON AIR cannot be deleted.", "ON AIR 中のクリップは削除できません。"},
    {"A clip currently in DSK cannot be deleted.", "DSK で使用中のクリップは削除できません。"},
    {"The clip cannot be deleted because DSK could not be turned off.", "DSK をオフにできなかったため、クリップを削除できません。"},
    {"The clip cannot be deleted because its preparation could not be released.", "準備状態を解除できなかったため、クリップを削除できません。"},
    {"ON AIR is unavailable.", "ON AIR を利用できません。"},
    {"The macro target no longer exists.", "マクロの対象のクリップがありません。"},
    {"Macro preparation and ON AIR support video, audio and still-image files in standard playlists only.", "マクロの準備と ON AIR は、通常のプレイリストの動画・音声・静止画ファイルだけに対応しています。"},
    {"The macro target is still being imported or converted.", "マクロの対象のクリップはまだ読み込み中または変換中です。"},
    {"The macro target file is unavailable.", "マクロの対象ファイルを利用できません。"},
    {"The macro target is currently used by DSK.", "マクロの対象のクリップは DSK で使用中です。"},
    {"Same-clip ON AIR retake is disabled.", "同じクリップを ON AIR し直す操作は無効になっています。"},
    {"A macro preparation or ON AIR request is already pending, or its ID is invalid.", "マクロの準備または ON AIR の要求が処理中か、ID が正しくありません。"},
    {"Manual ON AIR or automatic NEXT/GOTO/REPEAT is already using the standby player.", "手動の ON AIR または自動の NEXT/GOTO/REPEAT がスタンバイ用プレイヤーを使用中です。"},
    {"The macro crossfade duration is outside the supported range.", "マクロのクロスフェード時間が対応範囲外です。"},
    {"Timed ON AIR requires this exact clip to be ready.", "時刻指定の ON AIR には、このクリップの準備完了が必要です。"},
    {"The macro standby clip changed.", "マクロのスタンバイクリップが変わりました。"},
    {"The requested macro clip could not be prepared.", "マクロのクリップを準備できませんでした。"},
    {"The prepared macro clip could not be taken ON AIR.", "準備したマクロのクリップを ON AIR できませんでした。"},
    {"ON AIR could not switch OFF AIR.", "OFF AIR に切り替えられませんでした。"},
    {"Macro transport requires a supported file ON AIR.", "マクロの再生操作には、対応ファイルが ON AIR されている必要があります。"},
    {"ON AIR playback did not start.", "ON AIR の再生が始まりませんでした。"},
    {"ON AIR did not pause.", "ON AIR が一時停止しませんでした。"},
    {"Unknown macro transport operation.", "不明なマクロ再生操作です。"},
    {"A macro operation is already pending, or its ID is invalid.", "マクロ操作が処理中か、ID が正しくありません。"},
    {"The ON AIR clip changed while macro playback was starting.", "マクロの再生開始中に ON AIR クリップが変わりました。"},
    {"The macro playback rate or current media is unsupported.", "マクロの再生速度または現在の素材に対応していません。"},
    {"The macro playback rate was not applied.", "マクロの再生速度を適用できませんでした。"},
    {"OFF AIR released the macro standby reservation.", "OFF AIR によりマクロのスタンバイ予約を解除しました。"},
    {"MAL TAKE replaced the macro standby reservation.", "Filler Content の TAKE がマクロのスタンバイ予約に置き換わりました。"},
    {"The MAL item is not available.", "Filler Content の項目を利用できません。"},
    {"Manual ON AIR replaced the macro standby reservation.", "手動の ON AIR がマクロのスタンバイ予約に置き換わりました。"},
    {"Select a clip to take ON AIR.", "ON AIR するクリップを選択してください。"},
    {"Could not take the selected clip ON AIR.", "選択したクリップを ON AIR できませんでした。"},
    {"Could not retrieve the playlist clip to take ON AIR.", "ON AIR するプレイリストのクリップを取得できませんでした。"},
    {"Could not retrieve the latest clip information when ON AIR started.", "ON AIR 開始時に最新のクリップ情報を取得できませんでした。"},
    {"The clip was taken ON AIR, but Start Mode \"Play\" could not be started.", "ON AIR しましたが、開始モード「再生」を開始できませんでした。"},
    {"The macro standby reservation was replaced.", "マクロのスタンバイ予約が置き換わりました。"},
    {"The registered file could not be found.", "登録されているファイルが見つかりません。"},
    {"Automatic NEXT/GOTO/REPEAT preparation has priority over the macro standby reservation.", "自動の NEXT/GOTO/REPEAT の準備がマクロのスタンバイ予約より優先されます。"},
    {"The next playlist clip could not be prepared.", "次のプレイリストのクリップを準備できませんでした。"},
    {"The prepared next playlist clip could not be taken ON AIR.", "準備した次のプレイリストのクリップを ON AIR できませんでした。"},
    {"The prepared repeat could not be taken ON AIR.", "準備したリピートを ON AIR できませんでした。"},
    {"The repeat state could not be advanced.", "リピートを進められませんでした。"},
    {"The prepared repeat could not start playback.", "準備したリピートの再生を開始できませんでした。"},
    {"Could not execute End Mode \"%1\".", "終了モード「%1」を実行できませんでした。"},
    {"Select a valid playlist clip to send to DSK.", "DSK に送るプレイリストのクリップを選択してください。"},
    {"Could not prepare the DSK clip.", "DSK のクリップを準備できませんでした。"},
    {"Could not display DSK.", "DSK を表示できませんでした。"},
    {"Could not execute DSK End Mode \"Stop\".", "DSK の終了モード「停止」を実行できませんでした。"},
    {"Could not execute DSK End Mode \"Pause\".", "DSK の終了モード「一時停止」を実行できませんでした。"},
    {"Could not execute DSK End Mode \"Repeat\".", "DSK の終了モード「リピート」を実行できませんでした。"},
    {"Could not execute DSK End Mode \"GOTO\".", "DSK の終了モード「GOTO」を実行できませんでした。"},
    {"Could not execute DSK End Mode \"Next\".", "DSK の終了モード「ネクスト」を実行できませんでした。"},
    {"Could not turn DSK off.", "DSK をオフにできませんでした。"},
    {"Could not play the DSK media.", "DSK の素材を再生できませんでした。"},
    {"Could not pause the DSK media.", "DSK の素材を一時停止できませんでした。"},
    {"DSK playback failed.", "DSK の再生に失敗しました。"},
    {"Could not restore the still image for playback.", "静止画を再生用に復元できませんでした。"},
    {"Failed to seek to the In point before playback.", "再生前に In 点へ移動できませんでした。"},
    {"Playback failed.", "再生に失敗しました。"},
    {"Pause failed.", "一時停止に失敗しました。"},
    {"Playback rate change failed.", "再生速度を変更できませんでした。"},
    {"Could not retrieve the latest playlist clip information during end processing.", "終了処理中に最新のプレイリストのクリップ情報を取得できませんでした。"},
    {"No eligible GOTO destination is selected or available.", "GOTO の行き先が選択されていないか、利用できません。"},
    {"No eligible next playlist clip is available.", "次に再生できるプレイリストのクリップがありません。"},
    {"ON AIR seek failed.", "ON AIR の位置移動に失敗しました。"},
    {"Failed to switch OFF AIR. The playback state was not changed.", "OFF AIR に切り替えられませんでした。再生状態は変わっていません。"},
    {"MEDIA OFFLINE", "素材オフライン"},
    // Players / decks / DSK
    // VidDeck 1.23.2: Program stall report and the preparation deadline.
    {"ON AIR output stopped. Take the next clip; if it does not recover, restart VidDeck.", "ON AIR の出力が止まりました。次のクリップを ON AIR してください。回復しない場合は VidDeck を再起動してください。"},
    {"The player did not respond in time (the file itself may be fine).", "プレイヤーが時間内に応答しませんでした（ファイル自体は正常な可能性があります）。"},
    {"Media preparation was cancelled.", "素材の準備を取り消しました。"},
    {"No standby player is available.", "スタンバイ用プレイヤーがありません。"},
    {"Could not stop the previous input on the standby player.", "スタンバイ用プレイヤーの前の入力を停止できませんでした。"},
    {"This input type is unavailable.", "この入力の種類は利用できません。"},
    {"No video frame arrived before the preparation deadline.", "準備の期限までに映像が届きませんでした。"},
    {"DSK audio isolation could not be enforced.", "DSK の音声を分離できませんでした。"},
    {"Could not start repeated DSK playback.", "DSK のリピート再生を開始できませんでした。"},
    {"Could not stop the DSK media at its In point.", "DSK の素材を In 点で停止できませんでした。"},
    {"Could not start the DSK stop worker.", "DSK の停止処理を開始できませんでした。"},
    {"The previous DSK source is still stopping.", "前の DSK がまだ停止処理中です。"},
    {"Could not stop the DSK pipeline.", "DSK の再生を停止できませんでした。"},
    {"No playable video stream was found in the DSK clip.", "DSK のクリップに再生できる映像がありません。"},
    {"No DSK frame arrived before the preparation deadline.", "準備の期限までに DSK の映像が届きませんでした。"},
    {"Could not release the standby player.", "スタンバイ用プレイヤーを解放できませんでした。"},
    {"Could not stop the previous ON AIR deck.", "前の ON AIR デッキを停止できませんでした。"},
    {"DSK GPU layer is unavailable on this platform.", "この環境では DSK の GPU レイヤーを利用できません。"},
    {"Could not stop the EDIT pipeline.", "EDIT の再生を停止できませんでした。"},
    {"The previous EDIT source is still stopping.", "前の EDIT 素材がまだ停止処理中です。"},
    {"EDIT %1 failed.", "EDIT の %1 に失敗しました。"},
    // Media import / playlist files
    {"The media item could not be registered.", "素材を登録できませんでした。"},
    {"The media file does not exist.", "素材ファイルがありません。"},
    {"Media analysis failed unexpectedly.", "素材の解析に失敗しました。"},
    {"The media analysis worker could not start.", "素材の解析を開始できませんでした。"},
    {"The playlist changed while the file was being read. Please import it again.", "ファイルの読み込み中にプレイリストが変更されました。もう一度読み込んでください。"},
    {"Could not create the previous-session directory.", "前回のセッションを保存するフォルダーを作成できませんでした。"},
    {"Playlist import was cancelled.", "プレイリストの読み込みを取り消しました。"},
    {"Playlist JSON string exceeds %1 characters.", "プレイリストの JSON 文字列が %1 文字を超えています。"},
    {"Playlist JSON strings exceed %1 characters in total.", "プレイリストの JSON 文字列が合計 %1 文字を超えています。"},
    {"Playlist JSON exceeds %1 values.", "プレイリストの JSON の値が %1 個を超えています。"},
    {"Playlist JSON exceeds %1 bytes.", "プレイリストの JSON が %1 バイトを超えています。"},
    {"Invalid JSON at offset %1: %2", "JSON が正しくありません（位置 %1）：%2"},
    {"The playlist document root must be an object.", "プレイリストファイルの形式が正しくありません。"},
    {"This is not a VidDeck playlist document.", "VidDeck のプレイリストファイルではありません。"},
    {"Playlist document version %1 is not supported.", "プレイリストファイルのバージョン %1 には対応していません。"},
    {"Playlist document exceeds %1 playlists.", "プレイリストが %1 個を超えています。"},
    {"Playlist number %1 is duplicated.", "プレイリスト番号 %1 が重複しています。"},
    {"Playlist document exceeds %1 clips.", "クリップが %1 個を超えています。"},
    {"Playlist clip ID %1 is duplicated.", "クリップ ID %1 が重複しています。"},
    {"The playlist document contains no playlists.", "プレイリストファイルにプレイリストがありません。"},
    {"The active playlist number does not exist.", "選択中のプレイリスト番号がありません。"},
    {"Could not open the playlist file for writing:", "プレイリストファイルを書き込み用に開けませんでした："},
    {"Could not write the complete playlist file:", "プレイリストファイルを最後まで書き込めませんでした："},
    {"Could not finish writing the playlist file:", "プレイリストファイルの書き込みを完了できませんでした："},
    {"Could not open the playlist file:", "プレイリストファイルを開けませんでした："},
    {"Playlist file exceeds %1 bytes.", "プレイリストファイルが %1 バイトを超えています。"},
    {"Could not read the playlist file:", "プレイリストファイルを読み込めませんでした："},
    {"The playlist clip ID range is exhausted.", "クリップ ID の範囲を使い切りました。"},
    {"There is no playlist bulk operation to undo.", "元に戻せる一括操作はありません。"},
    {"Stop playout and wait for media imports before undoing.", "元に戻す前に、再生を止めて素材の読み込みが終わるのを待ってください。"},
    {"The deleted playlist number is already in use.", "削除したプレイリストの番号はすでに使われています。"},
    {"The next playlist clip ID must be positive.", "次のクリップ ID は正の値にしてください。"},
    {"Invalid playlist document ID.", "プレイリストファイルの ID が正しくありません。"},
    {"Invalid manual crossfade duration.", "クロスフェード時間が正しくありません。"},
    {"Playlist numbers must be positive.", "プレイリスト番号は正の値にしてください。"},
    {"Playlist %1 has an invalid mode.", "プレイリスト %1 のモードが正しくありません。"},
    {"Playlist clip ID 0 is invalid.", "クリップ ID 0 は使用できません。"},
    {"Clip ID %1 refers to missing playlist %2.", "クリップ ID %1 が存在しないプレイリスト %2 を参照しています。"},
    {"Playlist %1 has an invalid clip order at ID %2.", "プレイリスト %1 のクリップの順序が正しくありません（ID %2）。"},
    {"Clip ID %1 contains invalid settings.", "クリップ ID %1 の設定が正しくありません。"},
    {"Clip ID %1 has an invalid display color.", "クリップ ID %1 の表示色が正しくありません。"},
    {"Clip ID %1 has an invalid media type.", "クリップ ID %1 の素材の種類が正しくありません。"},
    {"Clip ID %1 has no media file path.", "クリップ ID %1 に素材ファイルのパスがありません。"},
    {"Clip ID %1 has an invalid source type.", "クリップ ID %1 のソースの種類が正しくありません。"},
    {"Clip ID %1 refers to missing GOTO target %2.", "クリップ ID %1 の GOTO 先 %2 がありません。"},
    {"Playback references must be released before importing a playlist.", "プレイリストを読み込む前に、再生中のクリップを解放してください。"},
    // Macros
    {"Unsupported endMode.", "対応していない終了モードです。"},
    {"Unsupported repeatEndMode.", "対応していないリピート終了後の動作です。"},
    {"Unknown setting %1.%2.", "不明な設定 %1.%2 です。"},
    {"Unknown clip setting: %1.", "不明なクリップ設定：%1"},
    {"OUT must be after IN.", "OUT は IN より後にしてください。"},
    {"GOTO requires a target clip.", "GOTO には行き先のクリップが必要です。"},
    {"Runtime value must be finite.", "値が正しくありません。"},
    {"Unsupported playback rate.", "対応していない再生速度です。"},
    {"Unknown runtime operation: %1.", "不明な操作：%1"},
    {"Too many macros.", "マクロが多すぎます。"},
    {"Macro ID is invalid or duplicated: %1.", "マクロ ID が正しくないか重複しています：%1"},
    {"Too many macro steps.", "マクロのステップが多すぎます。"},
    {"Invalid or duplicate step ID.", "ステップ ID が正しくないか重複しています。"},
    {"Unknown step type.", "不明なステップの種類です。"},
    {"Invalid document ID.", "ファイルの ID が正しくありません。"},
    {"Delay must be between 0 and 7 days.", "待ち時間は 0 ～ 7 日の範囲にしてください。"},
    {"Invalid crossfade duration.", "クロスフェード時間が正しくありません。"},
    {"Value must be finite.", "値が正しくありません。"},
    {"Unknown transport operation.", "不明な再生操作です。"},
    {"Target belongs to a different or unassigned document.", "対象のクリップが別のプレイリストファイルのものです。"},
    {"Target clip %1 is missing.", "対象のクリップ %1 がありません。"},
    {"GOTO target is missing or belongs to another document.", "GOTO 先がないか、別のプレイリストファイルのものです。"},
    {"Invalid or unsupported macro document format.", "マクロファイルの形式が正しくないか、対応していません。"},
    {"Invalid macro step %1 in %2.", "%2 のステップ %1 が正しくありません。"},
    {"Macro %1, step %2: %3", "マクロ %1、ステップ %2：%3"},
    // Redundancy
    {"Secondary is leading. Taking its project and ON AIR state; the primary leads again when the secondary goes OFF AIR.",
     "セカンダリーが主導しています。プロジェクトと ON AIR の状態を引き継ぎ、セカンダリーが OFF AIR するとプライマリーに戻ります。"},
    {"PRIMARY LOST - the secondary continues on its own (%1).", "プライマリー喪失 — セカンダリーが単独で継続します（%1）。"},
    {"SECONDARY LOST - the primary continues on its own (%1).", "セカンダリー喪失 — プライマリーが単独で継続します（%1）。"},
    {"Sync peer lost (%1).", "同期相手との接続が切れました（%1）。"},
    {"The primary operator asked to lead again. Handing over now.", "プライマリーのオペレーターが主導に戻ることを求めました。いま引き渡します。"},
    {"Primary is back and in step. It takes over when the secondary goes OFF AIR.", "プライマリーが復帰し、同期しました。セカンダリーが OFF AIR すると主導が戻ります。"},
    {"The primary leads again. The secondary follows.", "プライマリーが主導に戻りました。セカンダリーは追従します。"},
    {"The primary leads again.", "プライマリーが主導に戻りました。"},
    {"Media transfer failed: %1", "素材の転送に失敗しました：%1"},
    {"Redundancy could not start.", "二重化を開始できませんでした。"},
    {"UDP port %1 is in use: %2", "UDP ポート %1 は使用中です：%2"},
    {"Set the sync passphrase.", "同期のパスフレーズを設定してください。"},
    {"Set the peer address.", "相手の PC のアドレスを設定してください。"},
    {"Use a port between 1024 and 65530.", "ポートは 1024 ～ 65530 の範囲にしてください。"},
    {"TCP port %1/%2 is in use.", "TCP ポート %1/%2 は使用中です。"},
    // Switchers
    {"Released: the secondary PC controls the switcher", "二重化：スイッチャーはセカンダリーPCが制御しています"},
    {"Connecting", "接続中"},
    {"Transport disconnected.", "接続が切れました。"},
    {"Enter a valid IPv4 address.", "正しい IPv4 アドレスを入力してください。"},
    {"Enter the %1-character network password configured on the switcher.", "スイッチャーに設定した %1 文字のネットワークパスワードを入力してください。"},
    {"Enter the RS-232 adapter's COM port (for example COM3).", "RS-232 アダプターの COM ポートを入力してください（例：COM3）。"},
    {"Could not open RS-232 port (%1).", "RS-232 ポートを開けませんでした（%1）。"},
    {"Could not read RS-232 configuration.", "RS-232 の設定を読み取れませんでした。"},
    {"Could not configure RS-232 (8N1).", "RS-232 を設定できませんでした（8N1）。"},
    {"Command queue full.", "コマンドの待ち行列がいっぱいです。"},
    {"Command send failed.", "コマンドを送信できませんでした。"},
    {"Switcher is not ready or input is out of range.", "スイッチャーの準備ができていないか、入力番号が範囲外です。"},
    {"FTB is unavailable for this model or connection.", "この機種または接続方法では FTB を使えません。"},
    {"LAN FTB requires firmware %1 or later (reported: %2).", "LAN での FTB にはファームウェア %1 以降が必要です（現在：%2）。"},
    {"TCP connection timed out.", "TCP 接続がタイムアウトしました。"},
    {"No authentication result after sending the password. Check the password and reconnect manually.", "パスワード送信後に認証結果が返りません。パスワードを確認し、手動で再接続してください。"},
    {"No authentication prompt received. Another controller may hold the LAN session.", "認証の要求が届きません。別の機器が LAN 接続を使用している可能性があります。"},
    {"Read retry send failed.", "再読み取りの送信に失敗しました。"},
    {"Transport response timed out.", "応答がタイムアウトしました。"},
    {"No response to %1", "%1 に応答がありません"},
    {"Authentication response exceeded the limit.", "認証の応答が上限を超えました。"},
    {"Network password was rejected. Check the password and reconnect manually.", "ネットワークパスワードが拒否されました。パスワードを確認し、手動で再接続してください。"},
    {"Device authentication lockout is active. Wait for it to clear, then reconnect manually.", "機器の認証ロックがかかっています。解除されるまで待ってから、手動で再接続してください。"},
    {"Authentication send failed.", "認証の送信に失敗しました。"},
    {"Response frame exceeded the limit.", "応答が上限を超えました。"},
    {"Invalid PGM source or INPUT assignment response.", "PGM ソースまたは INPUT 割り当ての応答が正しくありません。"},
    {"Invalid parameter response.", "パラメーターの応答が正しくありません。"},
    {"Invalid input response.", "入力の応答が正しくありません。"},
    {"Device rejected command: %1", "機器がコマンドを拒否しました：%1"},
    {"Connected device does not match the selected model.", "接続した機器が選択した機種と一致しません。"},
    {"Invalid tally response.", "タリーの応答が正しくありません。"},
    {"Invalid tally value.", "タリーの値が正しくありません。"},
    {"USB MIDI control is unavailable for this model.", "この機種は USB MIDI で制御できません。"},
    {"Could not create the MIDI completion event.", "MIDI の処理を準備できませんでした。"},
    {"Selected switcher's MIDI input could not be opened.", "選択したスイッチャーの MIDI 入力を開けませんでした。"},
    {"Could not send the initial MIDI status query.", "最初の MIDI 状態確認を送信できませんでした。"},
    {"Roland V-8HD MIDI control is Windows-only.", "Roland V-8HD の MIDI 制御は Windows だけで使えます。"},
    {"FTB is unavailable over USB MIDI for this model.", "この機種は USB MIDI では FTB を使えません。"},
    {"MIDI status is not ready.", "MIDI の状態がまだ取得できていません。"},
    {"Set the switcher to PGM/PST mode before enabling input linking.", "入力の連動を有効にする前に、スイッチャーを PGM/PST モードにしてください。"},
    {"MIDI operation failed (%1).", "MIDI の操作に失敗しました（%1）。"},
    {"Roland MIDI output is unavailable or its queue is full.", "Roland への MIDI 出力が使えないか、待ち行列がいっぱいです。"},
    {"Roland MIDI output timed out. Reconnect the switcher to resume.", "Roland への MIDI 出力がタイムアウトしました。スイッチャーを再接続してください。"},
    {"WinMM MIDI output is unavailable on this platform.", "この環境では WinMM の MIDI 出力を使えません。"},
    {"Enter the VR-50HD MK II IPv4 address and TCP port (default 8023).", "VR-50HD MK II の IPv4 アドレスと TCP ポート（初期値 8023）を入力してください。"},
    {"Could not send VR-50HD MK II LAN command.", "VR-50HD MK II に LAN コマンドを送信できませんでした。"},
    {"Could not send VR-50HD MK II Telnet response.", "VR-50HD MK II に Telnet の応答を送信できませんでした。"},
    {"The LAN device did not identify itself as VR-50HDMK2.", "LAN の機器が VR-50HDMK2 として応答しませんでした。"},
    {"Invalid VR-50HD MK II version response.", "VR-50HD MK II のバージョン応答が正しくありません。"},
    {"Invalid VR-50HD MK II input status.", "VR-50HD MK II の入力状態が正しくありません。"},
    {"Switcher settings changed. Start a new report for the new configuration.", "スイッチャーの設定が変わりました。新しい設定でレポートを開始し直してください。"},
    {"Recording stopped.", "記録を停止しました。"},
    {"Application shutdown.", "アプリを終了しました。"},
    // Outputs / add-ons
    {"The selected output format is unavailable.", "選択した出力形式は利用できません。"},
    {"Fill and Key must use the same video format.", "Fill と Key は同じ映像形式にしてください。"},
    {"NDI add-on ABI 2 is required. Update VidDeck and viddeck-network-video-addon together. %1", "NDI アドオン（ABI 2）が必要です。VidDeck と NDI アドオンを一緒に更新してください。%1"},
    {"NDI output could not be started.", "NDI 出力を開始できませんでした。"},
    {"Network video worker failed.", "ネットワーク映像の処理に失敗しました。"},
    {"NDI runtime worker could not start: %1", "NDI の処理を開始できませんでした：%1"},
    {"NDI output worker failed.", "NDI 出力の処理に失敗しました。"},
    {"NDI output worker could not start: %1", "NDI 出力の処理を開始できませんでした：%1"},
    {"NDI output: GPU readback allocation failed.", "NDI 出力：GPU の読み出し領域を確保できませんでした。"},
    {"NDI output: GPU readback failed.", "NDI 出力：GPU からの読み出しに失敗しました。"},
    {"Return monitor output worker failed.", "返しモニター出力の処理に失敗しました。"},
    {"COM initialization failed: %1", "COM の初期化に失敗しました：%1"},
    {"Media Foundation initialization failed.", "Media Foundation の初期化に失敗しました。"},
    {"Shared memory is unavailable or another VidDeck owns the camera.", "共有メモリを利用できないか、別の VidDeck が仮想カメラを使用中です。"},
    {"Camera start failed: 0x%1", "仮想カメラを開始できませんでした：0x%1"},
    {"Program geometry changed; restart VidDeck.", "番組映像のサイズが変わりました。VidDeck を再起動してください。"},
    {"Return monitor: D3D11 device creation failed.", "返しモニター：D3D11 デバイスを作成できませんでした。"},
    {"Return monitor: camera texture creation failed.", "返しモニター：カメラ用テクスチャーを作成できませんでした。"},
    {"Could not save the downloaded package.", "ダウンロードしたパッケージを保存できませんでした。"},
    {"The package does not match the catalog.", "パッケージがカタログと一致しません。"},
    {"An add-on operation needs recovery.", "アドオンの操作を復旧する必要があります。"},
    {"Incompatible add-on interface.", "アドオンの版が対応していません。"},
    {"Update this add-on to enable runtime diagnostics.", "動作確認を使うには、このアドオンを更新してください。"},
    {"Unknown Controller skin: %1", "不明なスキン：%1"},
    {"Could not load Controller skin: %1 (%2)", "スキンを読み込めませんでした：%1（%2）"},
    {"Could not save the Controller skin setting.", "スキンの設定を保存できませんでした。"},
    {"HID capabilities unavailable", "HID 機器の情報を取得できません"},
};

struct Template {
  QRegularExpression pattern;
  QString japanese;
  QList<int> order;  // argument number of each capture group
};

struct Catalog {
  QHash<QString, QString> exact;
  QList<Template> templates;
};

const Catalog &catalog() {
  static const Catalog value = [] {
    Catalog c;
    static const QRegularExpression placeholder(QStringLiteral("%(\\d)"));
    for (const auto &[english, japanese] : kJapanese) {
      const QString en = QString::fromUtf8(english);
      const QString ja = QString::fromUtf8(japanese);
      if (!en.contains(placeholder)) {
        c.exact.insert(en, ja);
        continue;
      }
      Template t;
      QString regex = QStringLiteral("^");
      qsizetype last = 0;
      auto it = placeholder.globalMatch(en);
      while (it.hasNext()) {
        const auto m = it.next();
        regex += QRegularExpression::escape(en.mid(last, m.capturedStart() - last));
        regex += QStringLiteral("(.*?)");
        t.order.append(m.captured(1).toInt());
        last = m.capturedEnd();
      }
      regex += QRegularExpression::escape(en.mid(last)) + QStringLiteral("$");
      t.pattern = QRegularExpression(regex, QRegularExpression::DotMatchesEverythingOption);
      t.japanese = ja;
      c.templates.append(t);
    }
    return c;
  }();
  return value;
}

bool japaneseUi() {
  return uiText("runtime.language") == QStringLiteral("ja");
}

QString translateLine(const QString &line, int depth = 0) {
  const QString trimmed = line.trimmed();
  if (trimmed.isEmpty() || depth > 2) return line;
  const Catalog &c = catalog();
  if (const auto it = c.exact.constFind(trimmed); it != c.exact.cend()) return *it;
  for (const Template &t : c.templates) {
    const auto m = t.pattern.match(trimmed);
    if (!m.hasMatch()) continue;
    QString result = t.japanese;
    for (int i = 0; i < t.order.size(); ++i)
      result.replace(QStringLiteral("%") + QString::number(t.order[i]),
                     translateLine(m.captured(i + 1), depth + 1));
    return result;
  }
  // "VR-50HD MK II: <message>", "Roland V-160HD: <message>"
  const qsizetype colon = trimmed.indexOf(QStringLiteral(": "));
  if (colon > 0 && colon < 40) {
    const QString rest = trimmed.mid(colon + 2);
    const QString translated = translateLine(rest, depth + 1);
    if (translated != rest) return trimmed.left(colon) + QStringLiteral("：") + translated;
  }
  return line;
}

}  // namespace

QString localizeRuntimeText(const QString &text) {
  if (text.isEmpty() || !japaneseUi()) return text;
  QStringList lines = text.split(QLatin1Char('\n'));
  for (QString &line : lines) line = translateLine(line);
  return lines.join(QLatin1Char('\n'));
}

}  // namespace vtrpon
