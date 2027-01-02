import { i18n } from '@kit.LocalizationKit';

// Windows 11 ARM64 images listed by the Android app in WindowsImage.java.
export const WINDOWS_VERSION: string = '26H2';
const SERVER: string = 'http://dl.delivery.mp.microsoft.com/filestreamingservice/files/';
const BUILD: string = '26300.10251.261209-2346.26h2_ge_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_';

export class WindowsImage {
  readonly language: string;
  readonly name: string;
  readonly size: number;
  readonly sha256: string;
  readonly filename: string;
  readonly url: string;
  readonly culture: string;

  constructor(language: string, name: string, id: string, culture: string, size: number, sha256: string) {
    this.culture = culture;
    this.language = language;
    this.name = name;
    this.size = size;
    this.sha256 = sha256;
    this.filename = 'Windows11-' + WINDOWS_VERSION + '-Arm64-' + culture + '.esd';
    this.url = SERVER + id + '/' + BUILD + culture + '.esd';
  }
}

export const WINDOWS_IMAGES: WindowsImage[] = [
  new WindowsImage('en', 'English', 'a59019b7-e04b-4a43-8182-4b30dbd9e1f2', 'en-us', 6439436127,
    '72a1aa95966f4b077f97a048dcdbdc09166a9bb0b8a43effd384f3976783c77a'),
  new WindowsImage('zh', '简体中文', '46ffa33a-ee7f-4ca7-83c8-1505e8816c76', 'zh-cn', 6661209114,
    'b67c917daca0104ec1c01e35048f569026539d7f4ed082997d9200b7b055a795'),
  new WindowsImage('cs', 'Čeština', 'd92b1ee1-4bbe-4281-b9b6-004e64028c81', 'cs-cz', 6340174013,
    'e974ab13e42a1ede215644d3866fb3496e52dc906269337e0bc3b2af6393d08e'),
  new WindowsImage('de', 'Deutsch', 'a5341bd8-e05a-461c-931a-7191a97b8cff', 'de-de', 6469342677,
    'f3edbd771e9999ba9ad546b6f67d8064c3f1275866fad9bdcbcd770a0b09d082'),
  new WindowsImage('es', 'Español', 'c28d1a93-6df8-48e5-b904-a8d0d7d6aa4f', 'es-es', 6472373109,
    'ac16534403a3ffd83823090d0eed03b4f7db6ee8ea6d0fe9c90bb344603a97ac'),
  new WindowsImage('fr', 'Français', '5957d0b6-ace4-4fb7-91d8-030be41ec3dc', 'fr-fr', 6489542634,
    'a5df3a17177b51e7448dd14daa98b5a2e471bd10355f49e9c50106ebb4e72323'),
  new WindowsImage('it', 'Italiano', 'b493fa05-4ff4-48d3-8b3c-c64d9caabaf0', 'it-it', 6374838915,
    '5ec780825ed3d7b1380c446d849beb4ace7f30486cdb645ff1c678322e99c582'),
  new WindowsImage('nl', 'Nederlands', '221af3d8-60f4-4b57-ab72-0d2ac96f2302', 'nl-nl', 6336109980,
    'cfc6595e4ca10a4e924056151dc30236b07361fc2a5505eb24ec4515656740b8'),
  new WindowsImage('pl', 'Polski', '1cfacdf1-461a-46dc-85e5-3525163417a0', 'pl-pl', 6369858361,
    '65fbe204df1e8ae1a985dc5d989757803cbfbac5c073ada3e1bf1a1a7d8c23c4'),
  new WindowsImage('pt', 'Português (Brasil)', 'a88db6c5-2f70-4f5e-8d0f-ac2d045622e4', 'pt-br', 6418435708,
    '703d180e7926c5f8925437f409908ed5168343c4369187a2a384d568e7796f4b'),
  new WindowsImage('ro', 'Română', 'bad3e093-79e6-4e07-bb73-f28bc27b1e5f', 'ro-ro', 6292128484,
    '33364f7b034f7ea403fd6fd42314ff755196d8c352dfa008063e2d08ce4857be'),
  new WindowsImage('tr', 'Türkçe', '79dc69d6-8580-4965-b023-f091077d6696', 'tr-tr', 6351591531,
    'a89b36e5f53dbf3a81fa53f565be3b677870065ec876894d2a651bdb7cfe4896'),
  new WindowsImage('ru', 'Русский', 'be2c279f-ab4e-424e-8e25-4267630d575b', 'ru-ru', 6404653397,
    'd9d61be7bc21bfd3150a61bbbaf0207acd4320783191d7ae966bb611f0c8cee4'),
  new WindowsImage('uk', 'Українська', '9d89dfaf-70d5-461e-b036-18877d0acb77', 'uk-ua', 6338432100,
    'eaa6eeb71b622603cbf01f8aa12fe6e94c74a848b26137a08ce9ca955300adb3'),
  new WindowsImage('th', 'ไทย', '2a1acf89-fc64-4fcf-a79d-6752d9fc0dd5', 'th-th', 6351661769,
    'f66209077f76c5a3bc8bffffb0e2a4bf5f677ef52e0ff93580c6ebbe1fd63bd0'),
  new WindowsImage('ar', 'العربية', 'de43fd8e-d02d-4b22-be2e-6fa35c8bc643', 'ar-sa', 6404823326,
    '718d317583ab6503a5bb588c8a299886cc4dc0e3358687e8f08dc6d822d994b6'),
  new WindowsImage('ja', '日本語', 'bafa0a96-ff13-47cd-bc61-bae4222b259c', 'ja-jp', 6563094951,
    '03da463568f6b75b148de76ea78956222dcb8ad4bffd6c3e7d9118537a699f95'),
  new WindowsImage('ko', '한국어', '9c068c8a-3956-42f8-a3cd-fdcab3b80e42', 'ko-kr', 6378238619,
    '23a47a31e87698c77409a1d4f1fa5d564be7099dc898ad6e6e3cd630301ae62c'),
  new WindowsImage('zh-Hant', '繁體中文', 'b5ffe614-0f60-46e5-9374-e6ebfe4873c2', 'zh-tw', 6558194981,
    '982b22a43059c6800b8026e8b1ca1942b3a97663843d2fab0ee23151b690e757'),
];

export function defaultWindowsImage(locale: string = i18n.System.getSystemLanguage()): number {
  const parts = locale.trim().toLowerCase().split(/[-_]/);
  let language = parts[0];
  if (language === 'zh') {
    const scriptOrRegion = parts[1];
    if (scriptOrRegion === 'hant' || scriptOrRegion === 'tw' || scriptOrRegion === 'hk' || scriptOrRegion === 'mo') {
      language = 'zh-Hant';
    }
  }
  return Math.max(0, WINDOWS_IMAGES.findIndex((image: WindowsImage) => image.language === language));
}
