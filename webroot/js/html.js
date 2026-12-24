export function escapeHtml(value) {
  return String(value ?? '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&#39;');
}

class Markup {
  constructor(text) {
    this.text = text;
  }
}

function toMarkup(value) {
  if (value instanceof Markup) return value.text;
  if (Array.isArray(value)) return value.map(toMarkup).join('');
  if (value === null || value === undefined || value === false) return '';
  return escapeHtml(value);
}

// Template tag: every value is escaped unless it came from html`` itself.
export function html(strings, ...values) {
  return new Markup(strings.reduce((text, part, i) => text + toMarkup(values[i - 1]) + part));
}

export function render(element, markup) {
  element.innerHTML = toMarkup(markup);
}

export const $ = (selector, root = document) => root.querySelector(selector);
