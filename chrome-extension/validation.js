'use strict';
const CATEGORIES = ['adult_content', 'explicit_imagery', 'adult_services', 'suspicious_redirect', 'incorrect_classification', 'other'];

// Only the hostname of an ordinary web page leaves the extension.
function hostnameFromUrl(text) {
  let url;
  try { url = new URL(text); } catch { return null; }
  if (url.protocol !== 'http:' && url.protocol !== 'https:') return null;
  const host = url.hostname.replace(/\.$/, '');
  if (!host.includes('.') || host.startsWith('[') || /^[\d.]+$/.test(host)) return null;
  return host;
}

function buildMessage(message) {
  const { type, id, domain, category, comment = '' } = message || {};
  if (typeof id !== 'string' || !id || id.length > 64) throw new Error('bad request id');
  if (type === 'status' || type === 'open_dashboard') return { type, id };
  if (typeof domain !== 'string' || hostnameFromUrl(`https://${domain}/`) !== domain) throw new Error('bad domain');
  if (type === 'check') return { type, id, domain };
  if (type !== 'report') throw new Error('unknown request');
  if (!CATEGORIES.includes(category)) throw new Error('bad category');
  if (typeof comment !== 'string' || comment.length > 300) throw new Error('comment too long');
  return { type, id, domain, category, comment };
}

if (typeof module !== 'undefined') module.exports = { hostnameFromUrl, buildMessage, CATEGORIES };
