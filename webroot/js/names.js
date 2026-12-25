import { state } from './state.js';

const KNOWN_GAME_NAMES = {
  'com.tencent.ig': 'PUBG Mobile',
  'com.pubg.imobile': 'BGMI',
  'com.pubg.krmobile': 'PUBG Mobile KR',
  'com.vng.pubgmobile': 'PUBG Mobile VN',
  'com.rekoo.pubgm': 'PUBG Mobile TW',
  'com.tencent.iglite': 'PUBG Mobile Lite',
  'com.tencent.tmgp.pubgmhd': 'Peacekeeper Elite',
  'com.activision.callofduty.shooter': 'Call of Duty: Mobile',
  'com.garena.game.codm': 'COD Mobile (Garena)',
  'com.tencent.tmgp.cod': 'COD Mobile (CN)',
  'com.dts.freefireth': 'Free Fire',
  'com.dts.freefiremax': 'Free Fire MAX',
  'com.miHoYo.Yuanshen': 'Genshin Impact',
  'com.HoYoverse.hkrpgoversea': 'Honkai: Star Rail',
  'com.miHoYo.hkrpg': 'Honkai: Star Rail (CN)',
  'com.HoYoverse.Nap': 'Zenless Zone Zero',
  'com.kurogame.wutheringwaves.global': 'Wuthering Waves',
  'com.mobile.legends': 'Mobile Legends: Bang Bang',
  'com.levelinfinite.sgameGlobal': 'Honor of Kings',
  'com.levelinfinite.sgame': 'Honor of Kings',
  'com.tencent.tmgp.sgame': 'Honor of Kings (CN)',
  'com.roblox.client': 'Roblox',
  'com.epicgames.fortnite': 'Fortnite',
  'com.mojang.minecraftpe': 'Minecraft',
  'com.ea.gp.fifamobile': 'EA Sports FC Mobile',
  'com.ea.gp.apexlegendsmobilefps': 'Apex Legends Mobile',
  'com.miraclegames.farlight84': 'Farlight 84',
  'com.supercell.brawlstars': 'Brawl Stars',
  'com.supercell.clashofclans': 'Clash of Clans',
  'com.supercell.clashroyale': 'Clash Royale',
  'com.proximabeta.mf.uamo': 'Arena Breakout',
  'com.pearlabyss.blackdesertm.gl': 'Black Desert Mobile',
  'com.pearlabyss.blackdesertm': 'Black Desert Mobile (KR)',
  'com.proxima.dfm': 'Delta Force',
  'com.garena.game.df': 'Delta Force (Garena)',
  'com.garena.game.ffi': 'Free Fire India',
  'com.tencent.lolm': 'Wild Rift (CN)',
  'com.levelinfinite.aov': 'Arena of Valor',
  'com.ngame.allstar.eu': 'Arena of Valor EU',
  'com.tencent.ngjp': 'Arena of Valor JP',
  'com.garena.game.kgvn': 'Arena of Valor VN',
  'com.garena.game.kgid': 'Arena of Valor ID',
  'com.garena.game.kgth': 'Arena of Valor TH',
  'com.garena.game.kgtw': 'Arena of Valor TW',
  'com.garena.game.kgph': 'Arena of Valor PH',
  'com.mobile.legends.usa': 'Mobile Legends US',
  'com.moonton.mobilelegends.ymzg': 'Mobile Legends (CN)',
  'com.moonton.mobilelegends.samsung': 'Mobile Legends (Samsung)',
  'com.moonton.mobilelegends.huawei': 'Mobile Legends (Huawei)',
  'com.madfingergames.legends': 'Shadowgun Legends',
  'com.gameloft.android.ANMP.GloftA8HM': 'Asphalt 8',
  'com.gameloft.android.ANMP.GloftA9HM': 'Asphalt Legends'
};

const GAME_PKG_RE = /(tencent|krafton|pubg|mihoyo|hoyoverse|garena|gameloft|supercell|activision|epicgames|riotgames|roblox|mojang|kurogame|netmarble|nexon|pearlabyss|levelinfinite|proximabeta|miniclip|zynga|rovio|kiloo|outfit7|dts\.freefire|mobile\.legends|ea\.gp|arena|valorant|fortnite|brawlstars|clash|asphalt|codm|\bgame\b|\.game\.|\.games\b|fps|moba)/i;

export function isLikelyGame(pkg) {
  return pkg in KNOWN_GAME_NAMES || GAME_PKG_RE.test(pkg);
}

export function appName(pkg) {
  const label = state.apps?.get(pkg)?.name;
  if (label && label !== pkg) return label;
  if (KNOWN_GAME_NAMES[pkg]) return KNOWN_GAME_NAMES[pkg];
  // com.studio.superRacer -> Super Racer
  const last = pkg.split('.').pop().replace(/_/g, ' ').replace(/([a-z])([A-Z])/g, '$1 $2');
  return last.charAt(0).toUpperCase() + last.slice(1);
}

const BRAND_SPELLING = {
  REDMAGIC: 'RedMagic', ONEPLUS: 'OnePlus', POCO: 'POCO', ROG: 'ROG', IQOO: 'iQOO', ASUS: 'ASUS',
};

// Turns a profile key into a phone name: SAMSUNG_S24_ULTRA -> Samsung S24 Ultra
export function phoneName(key) {
  if (key === 'PACKAGES_THISDEVICE') return 'Your phone, other graphics';
  return key.split('_').filter(Boolean).map(word => {
    if (BRAND_SPELLING[word]) return BRAND_SPELLING[word];
    return /\d/.test(word) ? word : word.charAt(0) + word.slice(1).toLowerCase();
  }).join(' ');
}

export function phoneKey(name) {
  return name.trim().toUpperCase().replace(/[^A-Z0-9]+/g, '_').replace(/^_+|_+$/g, '');
}
