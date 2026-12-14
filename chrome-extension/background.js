'use strict';
importScripts('validation.js');
const HOST = 'com.pornblock.host';

chrome.runtime.onMessage.addListener((message, sender, respond) => {
  if (sender.id !== chrome.runtime.id) return false;
  let request;
  try { request = buildMessage(message); } catch (error) { respond({ ok: false, error: error.message }); return false; }
  chrome.runtime.sendNativeMessage(HOST, request, (reply) => {
    if (chrome.runtime.lastError) respond({ ok: false, error: 'PornBlock is not installed or not reachable.' });
    else if (!reply || reply.id !== request.id) respond({ ok: false, error: 'Unexpected reply.' });
    else respond(reply);
  });
  return true; // reply is asynchronous
});
