import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../web/game-locale.js', import.meta.url), 'utf8');
function fixture(saved, languages) {
  const title = { dataset: { worldText:'graphics' } };
  const window = {}, root = { lang: '' };
  let observer;
  const document = { documentElement:root, querySelectorAll:()=>[title] };
  const localStorage = { getItem: (key) => { assert.equal(key, 'florrio_lang'); return saved; } };
  vm.runInNewContext(source, { window, document, localStorage, navigator:{languages},
    MutationObserver:class { constructor(fn){ observer = fn; } observe(){} } });
  return { root, title, t:window.worldLocale.text, observer };
}
const cases = [
  ['en_US','Graphics settings'], ['zh_CN','图形设置'], ['zh_TW','圖形設定'],
  ['vi_VN','Cài đặt đồ họa'], ['pt_BR','Configurações gráficas'],
  ['ja_JP','グラフィック設定'], ['ru_RU','Настройки графики'],
];
test('all seven original locale choices cover every private game shell/graphics label', () => {
  for (const [saved,title] of cases) {
    const f=fixture(saved,['de-DE']);
    assert.equal(f.root.lang, saved.replace('_','-'));
    assert.equal(f.title.textContent, title);
    for (const k of ['loading','unsupported','errorDialog','retry','graphics','particles','saved','back'])
      assert.ok(f.t(k), saved+' '+k);
  }
});
test('automatic mirrors the native picker on unsupported regions and ordered preferences', () => {
  const cases = [
    [['pt-PT'], 'en-US'], [['zh-HK'], 'en-US'], [['zh-Hant'], 'en-US'],
    [['ru-UA'], 'en-US'], [['zh'], 'en-US'], [['vi'], 'en-US'], [['de-DE'], 'en-US'],
    [['de-DE','ja-JP'], 'ja-JP'], [['en-GB','ja-JP'],'ja-JP'],
    [['ru-RU','zh-CN'],'ru-RU'], [['zh-TW'], 'zh-TW'], [['vi-VN'], 'vi-VN'],
    [['en','ja-JP'],'en-US'], [['ja'], 'ja-JP'], [['ru'], 'ru-RU'], [['pt'], 'pt-BR'],
  ];
  for (const [languages,expected] of cases)
    for (const saved of [null,'','invalid']) assert.equal(fixture(saved,languages).root.lang,expected);
});
test('the running game uses the resolved native document language, never the browser default', () => {
  const f=fixture(null,['en-US']);
  f.root.lang='zh-TW'; f.observer();
  assert.equal(f.title.textContent, '圖形設定');
  assert.equal(f.t('retry'), '無法連線至遊戲伺服器，正在重試…');
  f.root.lang='unknown'; f.observer(); assert.equal(f.title.textContent,'Graphics settings');
  assert.equal(f.t('__proto__'), '');
});
