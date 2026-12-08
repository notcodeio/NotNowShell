# Донаты

Программа **бесплатная** (MIT). Донат — по желанию, отдельной «платной версии» нет.

## GitHub Sponsors

**Не подключаем** (мастер на github.com/sponsors можно закрыть и не отправлять на проверку). Для РФ выплаты на свой банк через Sponsors недоступны; fiscal host — только через отдельную организацию и заявку.

В репозитории **нет** `github:` в [.github/FUNDING.yml](../.github/FUNDING.yml) — на GitHub не висит кнопка Sponsor.

---

## Telegram Wallet — TON (крипта)

**Wallet** в Telegram: [@wallet](https://t.me/wallet) (раньше «Кошелёк»).

### Адрес для пополнения (NotNow Shell)

Сеть **TON**. Скопируйте адрес или отсканируйте QR:

```
UQAZz8LHnhRF8pEyukitRp_CpqwxqkweHsrfkYCTZg2h-hK7
```

![QR для перевода TON в Wallet](assets/ton-wallet-qr.png)

**Как отправить донат:** Telegram → **Wallet** → **Отправить** → вставьте адрес выше (или откройте QR камерой в Wallet). Сумма любая, необязательно.

⚠️ Проверяйте адрес по первым и последним символам. **Сид-фразу** (secret words) никому не пишите.

### Кнопка в программе (`buyUrl`)

*Поддержать NotNow Shell* открывает ссылку в браузере (Wallet сам по себе без веб-URL).

По умолчанию — **эта страница на GitHub** (адрес TON и QR):

`https://github.com/notcodeio/NotNowShell/blob/main/docs/DONATIONS.md`

| Другой `buyUrl` | Когда |
|-----------------|--------|
| `https://ko-fi.com/notcodeio` | Донат картой / PayPal |

---

## Ko-fi (по желанию, не крипта)

[ko-fi.com](https://ko-fi.com) — страница «купить кофе» для карты/PayPal. Ссылка уже в `FUNDING.yml`; страницу нужно создать на сайте.

---

## Где это видно

| Место | Настройка |
|--------|-----------|
| Кнопки рядом с репо на GitHub | `custom:` в FUNDING.yml (страница донатов, Ko-fi) |
| README | ссылка на эту страницу и Ko-fi |
| NotNow Shell | `[general] buyUrl` в `notnow.ini` |

После смены `buyUrl`: `NotNow.exe --reload` или перезапуск оболочки.