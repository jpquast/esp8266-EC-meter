async function setText(id, text) {
    document.getElementById(id).innerText = text;
}

async function fetchText(url) {
    const r = await fetch(url);
    const t = await r.text();
    if (!r.ok) throw new Error(t);
    return t;
}

async function updateVolt() {
    try {
        const t = await fetchText('/volt');     // returns averaged Volt
        setText('volt', t.trim());
    } catch (e) {
        setText('volt', 'Error');
    }
}

function extractField(s, key) {
    // finds "key=value" and returns just value (stops at comma)
    const i = s.indexOf(key + "=");
    if (i === -1) return null;
    const after = s.slice(i + key.length + 1);
    return after.split(",")[0].trim();
}

async function updateEC() {
    try {
        const t = await fetchText('/ec');
        const v = extractField(t, "ec_us");
        setText('ec', v ?? 'NA');
    } catch (e) {
        setText('ec', 'Error');
    }
}

async function updateEC25() {
    try {
        const t = await fetchText('/ec');
        const v25 = extractField(t, "ec25_us");
        setText('ec25', v25 ?? 'NA');
    } catch (e) {
        setText('ec25', 'Error');
    }
}

async function updateTemp() {
    // could also be read from the /ec response...
    try {
        const t = await fetchText('/temp');
        setText('temp', t.trim());
    } catch (e) {
        setText('temp', 'Error');
    }
}

// periodic updates
updateVolt();
updateEC();
updateEC25();
updateTemp();
setInterval(updateVolt, 1000);
setInterval(updateEC, 1000);
setInterval(updateEC25, 1000);
setInterval(updateTemp, 1000);

// helper to record a point
async function recordPoint(setName, pointNum, ecValue) {
    try {
        const t = await fetchText(`/record?set=${setName}&point=${pointNum}&ec=${ecValue}`);
        setText('status', t);
    } catch (e) {
        setText('status', e.message);
    }
}

// wire buttons (hard-coded EC values)
document.getElementById('low1').addEventListener('click', () => recordPoint('low', 1, 84));
document.getElementById('low2').addEventListener('click', () => recordPoint('low', 2, 1413));
document.getElementById('low3').addEventListener('click', () => recordPoint('low', 3, 2763));

document.getElementById('high1').addEventListener('click', () => recordPoint('high', 1, 4098));
document.getElementById('high2').addEventListener('click', () => recordPoint('high', 2, 6700));
document.getElementById('high3').addEventListener('click', () => recordPoint('high', 3, 12880));

// calibrate button
document.getElementById('calibrate').addEventListener('click', async () => {
    try {
        const t = await fetchText('/calibrate');
        setText('status', t);
    } catch (e) {
        setText('status', e.message);
    }
});

document.getElementById('zero').addEventListener('click', async () => {
    try {
        const t = await fetchText('/zero');
        setText('status', t);
    } catch (e) {
        setText('status', e.message);
    }
});
