// Private-server text around the original canvas. The game itself still uses its
// seven embedded dictionaries and its own restart-to-apply language picker.
(() => {
  'use strict';
  const rows = {
    'en-US': ['Loading…', 'Unsupported browser', 'The game could not load.', 'Can’t connect to the game server. Retrying…', 'Graphics settings', 'Hide Eternal and Unique petal particles', 'Saved in this browser.', 'Back to game'],
    'ja-JP': ['読み込み中…', '対応していないブラウザーです', 'ゲームを読み込めませんでした。', 'ゲームサーバーに接続できません。再試行中…', 'グラフィック設定', 'エターナルとユニークの花びらのパーティクルを非表示にする', 'このブラウザーに保存しました。', 'ゲームに戻る'],
    'pt-BR': ['Carregando…', 'Navegador incompatível', 'Não foi possível carregar o jogo.', 'Não foi possível conectar ao servidor. Tentando novamente…', 'Configurações gráficas', 'Ocultar partículas das pétalas Eternas e Únicas', 'Salvo neste navegador.', 'Voltar ao jogo'],
    'ru-RU': ['Загрузка…', 'Браузер не поддерживается', 'Не удалось загрузить игру.', 'Не удалось подключиться к серверу. Повторная попытка…', 'Настройки графики', 'Скрывать частицы вечных и уникальных лепестков', 'Сохранено в этом браузере.', 'Вернуться в игру'],
    'vi-VN': ['Đang tải…', 'Trình duyệt không được hỗ trợ', 'Không thể tải trò chơi.', 'Không thể kết nối với máy chủ. Đang thử lại…', 'Cài đặt đồ họa', 'Ẩn hiệu ứng hạt của cánh hoa Vĩnh Hằng và Độc Nhất', 'Đã lưu trên trình duyệt này.', 'Quay lại trò chơi'],
    'zh-CN': ['加载中…', '不支持此浏览器', '游戏加载失败。', '无法连接游戏服务器，正在重试…', '图形设置', '隐藏永恒和唯一花瓣的粒子效果', '已保存到当前浏览器。', '返回游戏'],
    'zh-TW': ['載入中…', '不支援此瀏覽器', '遊戲載入失敗。', '無法連線至遊戲伺服器，正在重試…', '圖形設定', '隱藏永恆和唯一花瓣的粒子效果', '已儲存到此瀏覽器。', '返回遊戲'],
  };
  const keys = ['loading', 'unsupported', 'errorDialog', 'retry', 'graphics', 'particles', 'saved', 'back'];
  const exact = value => Object.keys(rows).find(code =>
    code.toLowerCase() === String(value || '').replaceAll('_', '-').toLowerCase());
  function preferred() {
    let saved;
    try { saved = localStorage.getItem('florrio_lang'); } catch { /* optional storage */ }
    if (exact(saved)) return exact(saved);
    for (const raw of navigator.languages || [navigator.language]) {
      const tag = String(raw).replaceAll('_', '-').toLowerCase();
      if (exact(tag)) return exact(tag);
      // Frozen f1168 accepts these bare codes, but NOT arbitrary regions or
      // bare zh/vi. E.g. zh-HK and pt-PT skip to the next preferred language.
      const bare = { en: 'en-US', ja: 'ja-JP', pt: 'pt-BR', ru: 'ru-RU' };
      if (Object.hasOwn(bare, tag)) return bare[tag];
    }
    return 'en-US';
  }
  const root = document.documentElement;
  root.lang = preferred(); // Before WASM startup, or on the standalone graphics page.
  function text(key) {
    // f1168 publishes the exact resolved game locale to <html lang> on start.
    const code = exact(root.lang) || 'en-US';
    const index = keys.indexOf(key);
    return index < 0 ? '' : rows[code][index];
  }
  function refresh() {
    for (const el of document.querySelectorAll('[data-world-text]'))
      el.textContent = text(el.dataset.worldText);
  }
  window.worldLocale = Object.freeze({ text, refresh });
  refresh();
  new MutationObserver(refresh).observe(root, { attributes: true, attributeFilter: ['lang'] });
})();
