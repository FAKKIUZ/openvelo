// The script of the phone page (ov_upload_page.inc), run by Node with a made-up page and network: sending routes.
//   make phone-script-test      (needs node; not part of `make check`)
// SPDX-License-Identifier: GPL-3.0-or-later
const assert = require('assert'), fs = require('fs');
const IDS = [...'rfbmghqnkcoswde'];                       // the ids the script uses as globals

async function send(html, names, replies) {               // reply: [ok, text], or null when the network is gone
    const src = html.split('<script>')[1].split('</script>')[0], el = {}, urls = [];
    for (const i of IDS) el[i] = { textContent: '', value: '', files: [], insertAdjacentHTML() {}, querySelectorAll: () => [] };
    const fetch = async (url) => {
        if (url === '/rides') return { text: async () => '' };
        assert(el.b.disabled, 'the button works while files are sent');
        urls.push(url.replace(/t=\d+/, 't=T'));
        const r = replies[urls.length - 1];
        if (!r) throw new Error('network');
        return { ok: r[0], text: async () => r[1] };
    };
    new Function(...IDS, 'fetch', src)(...IDS.map((i) => el[i]), fetch);
    el.f.files = names.map((name) => ({ name }));
    await el.b.onclick();
    assert(!el.b.disabled);
    return [el.m.textContent, urls];
}

(async () => {
    const texts = [['Scegli un file GPX', 'Percorsi ricevuti', 'Invio non riuscito'], ['Choose a GPX file', 'Routes received', 'Sending failed']];
    for (const [k, [choose, received, failed]] of texts.entries()) {
        const html = fs.readFileSync(process.argv[2 + k], 'utf8');
        assert.deepStrictEqual(await send(html, [], []), [choose, []]);
        assert.deepStrictEqual(await send(html, ['a b.gpx'], [[true, 'fine']]), ['fine\n', ['/upload?t=T&i=1&n=1&name=a%20b.gpx']]);
        assert.deepStrictEqual((await send(html, ['a.gpx'], [[false, 'bad']]))[0], 'bad\n');
        assert.deepStrictEqual((await send(html, ['a.gpx', 'b.gpx'], [[true, 'x'], [true, 'x']]))[0], received + ': 2/2\n');
        const [text, urls] = await send(html, ['a.gpx', 'b&c.gpx', 'd.gpx'], [[true, 'x'], [false, 'bad'], null]);
        assert.strictEqual(text, `${received}: 1/3\nb&c.gpx: bad\nd.gpx: ${failed}\n`);   // a bad file does not stop the others
        assert.strictEqual(urls[1], '/upload?t=T&i=2&n=3&name=b%26c.gpx');
    }
    console.log('PASS: script of the phone page');
})().catch((e) => { console.error(e); process.exit(1); });
