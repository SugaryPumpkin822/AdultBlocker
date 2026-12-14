'use strict';
const $ = (id) => document.getElementById(id);
const send = (message) => chrome.runtime.sendMessage({ id: crypto.randomUUID(), ...message });

async function start() {
  const [tab] = await chrome.tabs.query({ active: true, currentWindow: true });
  const domain = hostnameFromUrl(tab?.url ?? '');
  $('domain').textContent = domain ?? 'This page cannot be reported';
  const status = await send({ type: 'status' });
  $('connection').textContent = status.ok
    ? `Connected (v${status.version}), protection ${status.protection ? 'on' : 'OFF'}` : status.error;
  if (!status.ok || !domain) return;
  const check = await send({ type: 'check', domain });
  $('decision').textContent = check.ok ? `Classification: ${check.decision}` : check.error;
  $('report').disabled = false;
  $('report').onclick = () => { $('form').hidden = false; $('report').hidden = true; };
  $('submit').onclick = async () => {
    $('submit').disabled = true;
    const reply = await send({ type: 'report', domain, category: $('category').value, comment: $('comment').value });
    $('result').textContent = reply.ok
      ? (reply.result === 'duplicate' ? 'Already waiting for review.' : 'Report received for review.') : reply.error;
    $('submit').disabled = reply.ok;
  };
}

$('dashboard').onclick = async (event) => {
  event.preventDefault();
  const reply = await send({ type: 'open_dashboard' });
  if (!reply.ok) $('result').textContent = reply.error;
};
start().catch((error) => { $('connection').textContent = error.message; });
