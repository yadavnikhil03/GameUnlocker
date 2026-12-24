import { $, html, render } from './html.js';
import { phoneName } from './names.js';
import { phoneDrawing, phoneFinish } from './phone-art.js';
import { phones } from './state.js';

const SETTLE_MS = 90;

const label = key => (key ? phoneName(key) : 'Your own phone');

// Phones side by side, the one in the middle is chosen. They are radio buttons, so
// tapping, swiping and the arrow keys all end up in the form as "phone".
export function showPhoneStage(form, { title, chosen }) {
  const keys = ['', ...Object.keys(phones())];
  const stage = $('.stage-phones', form);
  render(stage, html`
    <div class="stage-track" role="radiogroup" aria-label="Which phone should it see?">
      ${keys.map(key => html`
        <label class="stage-phone">
          <input type="radio" name="phone" value="${key}" aria-label="${label(key)}" ${key === chosen && html`checked`}>
          ${phoneDrawing(key)}
        </label>`)}
    </div>
    <p class="stage-name"><span>${title}</span><strong></strong><span class="stage-model"></span></p>`);

  const track = $('.stage-track', stage);
  const slides = [...track.children];
  const inputs = slides.map(slide => $('input', slide));
  const finishes = keys.map(phoneFinish);

  const show = () => {
    const key = form.elements.phone.value;
    form.classList.remove(...finishes);
    form.classList.add(phoneFinish(key));
    $('.stage-name strong', stage).textContent = label(key);
    $('.stage-model', stage).textContent = phones()[key]?.MODEL || (key ? 'Same model, other graphics' : 'Nothing is changed');
  };
  // Set while the track scrolls to a phone that is already chosen. Until the user
  // touches the track again, its position must not change the choice.
  let isCentring = false;
  const centre = behavior => {
    isCentring = true;
    const slide = slides[inputs.findIndex(input => input.checked)];
    track.scrollTo({ left: slide.offsetLeft - (track.clientWidth - slide.clientWidth) / 2, behavior });
  };
  for (const type of ['touchmove', 'wheel']) {
    track.addEventListener(type, () => { isCentring = false; }, { passive: true });
  }

  form.addEventListener('change', event => {
    if (event.target.name !== 'phone') return;
    show();
    centre('smooth');
  });

  const settleOnNearest = () => {
    if (isCentring) return;
    const middle = track.scrollLeft + track.clientWidth / 2;
    const distance = slide => Math.abs(slide.offsetLeft + slide.clientWidth / 2 - middle);
    const nearest = slides.reduce((best, slide) => (distance(slide) < distance(best) ? slide : best));
    const input = $('input', nearest);
    if (input.checked) return;
    input.checked = true;
    input.dispatchEvent(new Event('change', { bubbles: true }));
  };

  // Older WebViews have no scrollend event.
  let settle;
  track.addEventListener('scroll', () => {
    clearTimeout(settle);
    settle = setTimeout(settleOnNearest, SETTLE_MS);
  });

  show();
  // The dialog may not be open yet, and a hidden track cannot scroll.
  requestAnimationFrame(() => centre('auto'));
}
