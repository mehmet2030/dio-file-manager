/* Dio File Manager Launch Video 3 v3 — Shared Kit (Light Studio Spine + Halo Dark App Chrome)
 * Deterministic GSAP choreography, Uniform whole-window camera framing, offline fonts only.
 */
(function (global) {
  "use strict";

  const SPACING = 680;
  const CENTER_X = 960;
  const RAIL_CENTER_Y = 528;
  const PILL_H = 132;

  const PILLS = [
    { id: "wine", num: "01", label: "Win+E", w: 400, sub: "One switch \u00b7 Reversible \u00b7 Zero admin" },
    { id: "zoom", num: "02", label: "Live Zoom", w: 448, sub: null },
    { id: "grew", num: "03", label: "What Grew", w: 460, sub: null },
    { id: "tree", num: "04", label: "Disk Tree", w: 436, sub: "Ctrl+3" },
    { id: "justmade", num: "05", label: "Just Made", w: 448, sub: "Move to Trash \u00b7 Ctrl+Z" },
    { id: "compare", num: "06", label: "Blink Compare", w: 484, sub: null },
    { id: "keyboard", num: "07", label: "Either Keyboard", w: 516, sub: null },
    { id: "ai", num: "08", label: "Local CLI AI", w: 468, sub: "Your installed CLI \u00b7 Zero bundled models \u00b7 Zero API keys" }
  ];

  // Precompute exact pill center coordinates along rail space (pill 0 centered at x = 0)
  PILLS.forEach(function (p, i) {
    p.cx = i * SPACING;
    p.left = p.cx - p.w / 2;
    p.right = p.cx + p.w / 2;
  });

  const SHARED_CSS = `
    .dk-scene {
      position: absolute;
      inset: 0;
      width: 1920px;
      height: 1080px;
      overflow: hidden;
      background: #F3F5FB;
      font-family: "DM Sans", "Segoe UI Variable", sans-serif;
      color: #0E1424;
      user-select: none;
    }

    /* Light Studio Canvas (#F3F5FB + 40px hairline grid) */
    .dk-studio-bg {
      position: absolute;
      inset: 0;
      background: radial-gradient(ellipse 80% 75% at 50% 50%, #F9FAFE 0%, #EEF1FA 100%);
    }
    .dk-studio-grid {
      position: absolute;
      inset: 0;
      background-image:
        linear-gradient(to right, rgba(90, 109, 245, 0.065) 1px, transparent 1px),
        linear-gradient(to bottom, rgba(90, 109, 245, 0.065) 1px, transparent 1px);
      background-size: 40px 40px;
    }

    /* Pill-Spine Layer */
    .dk-spine-stage {
      position: absolute;
      inset: 0;
      z-index: 10;
    }
    .dk-spine-chrome {
      position: absolute;
      inset: 0;
      pointer-events: none;
    }
    .dk-toolkit {
      position: absolute;
      left: 112px;
      top: 80px;
      font-family: "DM Sans", sans-serif;
      font-weight: 600;
      font-size: 32px;
      line-height: 36px;
      letter-spacing: -0.015em;
      color: #1E2538;
      padding-bottom: 8px;
      border-bottom: 3px solid #5A6DF5;
    }
    .dk-counter {
      position: absolute;
      right: 112px;
      top: 84px;
      font-family: "DM Sans", sans-serif;
      font-weight: 600;
      font-size: 28px;
      line-height: 32px;
      letter-spacing: 0.04em;
      color: #6D7792;
      font-variant-numeric: tabular-nums;
    }

    /* Horizontal Connected 8-Pill Rail */
    .dk-rail-wrap {
      position: absolute;
      left: 0;
      top: 0;
      width: 1920px;
      height: 1080px;
      overflow: hidden;
      pointer-events: none;
    }
    .dk-rail {
      position: absolute;
      left: 0;
      top: 0;
      width: 6000px;
      height: 1080px;
      will-change: transform;
    }
    .dk-link-svg {
      position: absolute;
      top: ${RAIL_CENTER_Y - 32}px;
      height: 64px;
      overflow: visible;
    }
    .dk-pill {
      position: absolute;
      top: ${RAIL_CENTER_Y - PILL_H / 2}px;
      height: ${PILL_H}px;
      border-radius: ${PILL_H / 2}px;
      display: flex;
      align-items: center;
      justify-content: center;
      white-space: nowrap;
      overflow: hidden;
      background: #FFFFFF;
      border: 3px solid #0E1424;
      box-shadow: 0 10px 26px rgba(14, 20, 36, 0.06);
    }
    .dk-pill.is-done {
      background: #EEF2FD;
      border: 2.5px solid #8E9AC0;
      box-shadow: 0 6px 18px rgba(90, 109, 245, 0.08);
    }
    .dk-pill-cobalt {
      position: absolute;
      inset: -3px;
      border-radius: ${PILL_H / 2}px;
      background: linear-gradient(135deg, #5A6DF5 0%, #4B83F2 100%);
      opacity: 0;
      pointer-events: none;
    }
    .dk-pill-done-bg {
      position: absolute;
      inset: 0;
      border-radius: ${PILL_H / 2}px;
      background: #EEF2FD;
      opacity: 0;
      pointer-events: none;
    }
    .dk-pill-text {
      position: relative;
      z-index: 2;
      display: inline-flex;
      align-items: center;
      justify-content: center;
      gap: 14px;
      font-family: "DM Sans", "Segoe UI Variable", sans-serif;
      font-weight: 700;
      font-size: 48px;
      line-height: 1;
      letter-spacing: -0.025em;
      color: #0E1424;
    }
    .dk-pill.is-done .dk-pill-text {
      color: #3E4863;
      font-weight: 600;
      font-size: 44px;
    }
    .dk-pill-text-active {
      position: absolute;
      inset: 0;
      z-index: 3;
      display: flex;
      align-items: center;
      justify-content: center;
      font-family: "DM Sans", "Segoe UI Variable", sans-serif;
      font-weight: 700;
      font-size: 50px;
      line-height: 1;
      letter-spacing: -0.025em;
      color: #FFFFFF;
      opacity: 0;
      pointer-events: none;
    }
    .dk-pill-check {
      display: inline-flex;
      align-items: center;
      justify-content: center;
      width: 34px;
      height: 34px;
      flex: none;
    }
    .dk-pill-sub {
      position: absolute;
      left: 0;
      right: 0;
      top: 636px;
      text-align: center;
      font-family: "DM Sans", "Segoe UI Variable", sans-serif;
      font-weight: 500;
      font-size: 32px;
      line-height: 40px;
      letter-spacing: -0.01em;
      color: #46506B;
      opacity: 0;
    }

    /* Opaque Halo Dark UI Layer + Cobalt Leading Edge */
    .dk-ui-stage {
      position: absolute;
      inset: 0;
      width: 1920px;
      height: 1080px;
      z-index: 20;
      background: #070910;
      overflow: hidden;
      font-family: "Segoe UI Variable", "Vazirmatn", "DM Sans", sans-serif;
      color: #EFF2F8;
    }
    .dk-wipe-edge {
      position: absolute;
      top: 0;
      left: 0;
      width: 4px;
      height: 1080px;
      background: #5A6DF5;
      box-shadow: 0 0 16px rgba(90, 109, 245, 0.55);
      z-index: 25;
      opacity: 0;
      pointer-events: none;
    }

    /* Opaque Light Studio Return Wipe (end of UI demo -> next pill spine) */
    .dk-return-wipe {
      position: absolute;
      inset: 0;
      width: 1920px;
      height: 1080px;
      z-index: 40;
      pointer-events: none;
      clip-path: inset(0px 0px 0px 1920px);
    }
    .dk-return-edge {
      position: absolute;
      top: 0;
      left: 0;
      width: 4px;
      height: 1080px;
      background: #5A6DF5;
      box-shadow: 0 0 16px rgba(90, 109, 245, 0.55);
      z-index: 45;
      opacity: 0;
      pointer-events: none;
    }

    /* Pointer Cursor */
    .dk-cursor {
      position: absolute;
      left: 0;
      top: 0;
      width: 44px;
      height: 52px;
      z-index: 35;
      pointer-events: none;
      filter: drop-shadow(0 6px 12px rgba(0, 0, 0, 0.50));
    }
  `;

  const DIO_CHROME_CSS = `
    /* Authentic 1160x648 Halo Dark Dio File Manager Window (ZERO transform:scale!) */
    .dk-mat {
      position: absolute;
      inset: 0;
      background: radial-gradient(ellipse 85% 75% at 50% 44%, #0E1220 0%, #070910 100%);
    }
    .dk-win {
      position: absolute;
      left: 53.33px;
      top: 32px;
      width: 1173.33px;
      height: 656px;
      border-radius: 10.67px;
      background: #10131C;
      border: 0.67px solid rgba(255, 255, 255, 0.10);
      box-shadow: 0 21.33px 56px rgba(0, 0, 0, 0.68);
      overflow: hidden;
      font-family: "Segoe UI Variable", "Vazirmatn", sans-serif;
      color: #EFF2F8;
    }
    .dk-side-wrap {
      position: absolute;
      left: 0;
      top: 0;
      width: 240px;
      height: 656px;
      overflow: hidden;
      z-index: 4;
    }
    .dk-side {
      position: absolute;
      left: 0;
      top: 0;
      width: 240px;
      height: 656px;
      background: #060810;
      border-right: 0.67px solid rgba(255, 255, 255, 0.08);
    }
    .dk-side-hdr {
      position: relative;
      height: 45.33px;
      width: 240px;
      display: flex;
      align-items: center;
      justify-content: flex-end;
      padding-right: 12px;
    }
    .dk-side-menu-btn {
      width: 29.33px;
      height: 29.33px;
      border-radius: 6.67px;
      display: flex;
      align-items: center;
      justify-content: center;
    }
    .dk-side-menu-btn.is-active {
      background: rgba(255, 255, 255, 0.10);
    }
    .dk-side-list {
      padding: 2.67px 8px 0;
    }
    .dk-sbr {
      height: 30.67px;
      border-radius: 8px;
      padding: 0 9.33px 0 10.67px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      font-size: 13.33px;
      font-weight: 400;
      color: #CFD5E6;
      margin-bottom: 1.33px;
    }
    .dk-sbr.sel {
      background: rgba(138, 180, 255, 0.20);
      color: #EFF2F8;
      font-weight: 600;
    }
    .dk-sbr-left {
      display: flex;
      align-items: center;
      gap: 10.67px;
      min-width: 0;
    }
    .dk-sbr svg {
      width: 14.67px;
      height: 14.67px;
      flex: none;
      fill: none;
      stroke: #A7B0C6;
      stroke-width: 1.75;
      stroke-linecap: round;
      stroke-linejoin: round;
    }
    .dk-sbr.sel svg {
      stroke: #8AB4FF;
    }
    .dk-sb-cnt {
      font-size: 11.33px;
      font-weight: 600;
      color: #9AA3BE;
      font-variant-numeric: tabular-nums;
    }
    .dk-sb-div {
      height: 0.67px;
      margin: 8px 10.67px;
      background: rgba(255, 255, 255, 0.08);
    }
    .dk-drv {
      height: 38.67px;
      border-radius: 8px;
      padding: 5.33px 9.33px 4px 10.67px;
      margin: 0 8px 2.67px;
      display: flex;
      align-items: flex-start;
      gap: 10.67px;
      color: #CFD5E6;
    }
    .dk-drv.sel {
      background: rgba(138, 180, 255, 0.20);
      color: #EFF2F8;
    }
    .dk-drv svg {
      width: 14.67px;
      height: 14.67px;
      margin-top: 2px;
      flex: none;
      fill: none;
      stroke: #A7B0C6;
      stroke-width: 1.75;
      stroke-linecap: round;
      stroke-linejoin: round;
    }
    .dk-drv.sel svg {
      stroke: #8AB4FF;
    }
    .dk-drv-body {
      flex: 1;
      min-width: 0;
    }
    .dk-drv-top {
      display: flex;
      align-items: center;
      justify-content: space-between;
      font-size: 12.67px;
      line-height: 16px;
      white-space: nowrap;
    }
    .dk-drv-chip {
      padding: 1.33px 5.33px;
      border-radius: 5.33px;
      background: rgba(138, 180, 255, 0.18);
      color: #8AB4FF;
      font-size: 10px;
      font-weight: 600;
      font-variant-numeric: tabular-nums;
    }
    .dk-drv-bar {
      position: relative;
      margin-top: 5.33px;
      width: 100%;
      height: 3.33px;
      border-radius: 2px;
      background: #2C3144;
      overflow: hidden;
    }
    .dk-drv-fill {
      position: absolute;
      left: 0;
      top: 0;
      height: 100%;
      background: #6B94E8;
      border-radius: 2px;
    }
    .dk-drv-grow {
      position: absolute;
      top: 0;
      height: 100%;
      background: #BFD8FF;
      border-radius: 0 2px 2px 0;
    }
    .dk-other-loc {
      height: 29.33px;
      padding: 0 18.67px;
      display: flex;
      align-items: center;
      gap: 10.67px;
      font-size: 12.67px;
      color: #B4BCCF;
    }
    .dk-other-loc svg {
      width: 13.33px;
      height: 13.33px;
      fill: none;
      stroke: #A7B0C6;
      stroke-width: 1.75;
      stroke-linecap: round;
    }

    /* Content Header Bar (45.33px native at 1760x984) */
    .dk-hdr {
      position: absolute;
      left: 240px;
      top: 0;
      right: 0;
      height: 45.33px;
      display: flex;
      align-items: center;
      gap: 5.33px;
      padding: 0 12px 0 10.67px;
      background: #10131C;
      z-index: 6;
    }
    .dk-hdr svg {
      flex: none;
      fill: none;
      stroke: #AEB6CC;
      stroke-width: 1.75;
      stroke-linecap: round;
      stroke-linejoin: round;
    }
    .dk-hbtn {
      width: 32px;
      height: 32px;
      border-radius: 8px;
      display: flex;
      align-items: center;
      justify-content: center;
      flex: none;
    }
    .dk-hbtn.dim svg {
      stroke: #5A6278;
    }
    .dk-hbtn.is-active {
      background: rgba(255, 255, 255, 0.10);
    }
    .dk-path {
      flex: 1;
      min-width: 120px;
      max-width: 640px;
      height: 32px;
      border-radius: 9.33px;
      background: #0A0C15;
      border: 0.67px solid rgba(255, 255, 255, 0.10);
      display: flex;
      align-items: center;
      gap: 8px;
      padding: 0 12px;
      font-size: 14px;
      color: #9FA8C4;
      white-space: nowrap;
      overflow: hidden;
    }
    .dk-path b {
      font-weight: 600;
      color: #EFF2F8;
    }
    .dk-path .dk-psep {
      display: inline-flex;
      align-items: center;
      opacity: 0.65;
    }
    .dk-hsp {
      flex: 1 1 16px;
      min-width: 10.67px;
    }
    .dk-vbtn {
      height: 30.67px;
      width: 64px;
      border-radius: 8px;
      display: flex;
      align-items: center;
      justify-content: center;
      gap: 6.67px;
      flex: none;
      border: 0.67px solid transparent;
    }
    .dk-vbtn.is-open {
      background: rgba(138, 180, 255, 0.16);
      border-color: rgba(138, 180, 255, 0.34);
    }
    .dk-vbtn.is-open svg {
      stroke: #8AB4FF;
    }
    .dk-wbs {
      display: flex;
      align-items: center;
      gap: 6.67px;
      margin-left: 8px;
      flex: none;
    }
    .dk-wbtn {
      width: 24px;
      height: 24px;
      border-radius: 12px;
      background: rgba(255, 255, 255, 0.10);
      display: flex;
      align-items: center;
      justify-content: center;
    }
    .dk-wbtn svg {
      width: 12px;
      height: 12px;
      stroke: #C2C9DC;
      stroke-width: 1.75;
    }

    /* Main Content Pane */
    .dk-content {
      position: absolute;
      left: 240px;
      top: 45.33px;
      right: 0;
      bottom: 0;
      overflow: hidden;
      background: #10131C;
    }

    /* Narrow Bottom Bar (< 455.33px / 682.67px native) */
    .dk-bbar {
      position: absolute;
      left: 0;
      right: 0;
      bottom: 0;
      height: 45.33px;
      background: #10131C;
      border-top: 0.67px solid rgba(255, 255, 255, 0.09);
      display: none;
      align-items: center;
      padding: 0 12px;
      gap: 5.33px;
      z-index: 12;
    }
    .dk-bbar svg {
      fill: none;
      stroke: #AEB6CC;
      stroke-width: 1.75;
      stroke-linecap: round;
      stroke-linejoin: round;
    }

    /* Authentic Opaque Halo Dark View Options Popover */
    .dk-vpop {
      position: absolute;
      right: 109.33px;
      top: 42.67px;
      width: 298.67px;
      padding: 13.33px;
      border-radius: 12px;
      background: #171B27;
      border: 0.67px solid rgba(255, 255, 255, 0.14);
      box-shadow: 0 18.67px 46.67px rgba(0, 0, 0, 0.72);
      z-index: 24;
      opacity: 0;
      pointer-events: none;
    }
    .dk-vpop-seg {
      display: grid;
      grid-template-columns: repeat(3, 1fr);
      gap: 4px;
      padding: 4px;
      border-radius: 9.33px;
      background: #0E111B;
      border: 0.67px solid rgba(255, 255, 255, 0.08);
    }
    .dk-vpop-btn {
      height: 34.67px;
      border-radius: 6.67px;
      display: flex;
      align-items: center;
      justify-content: center;
      gap: 5.33px;
      font-size: 12px;
      font-weight: 500;
      color: #B4BCCF;
    }
    .dk-vpop-btn svg {
      width: 13.33px;
      height: 13.33px;
      fill: none;
      stroke: currentColor;
      stroke-width: 1.75;
      stroke-linecap: round;
      stroke-linejoin: round;
    }
    .dk-vpop-btn.sel {
      background: rgba(138, 180, 255, 0.22);
      color: #EFF2F8;
      font-weight: 600;
    }
    .dk-vpop-btn.sel svg {
      stroke: #8AB4FF;
    }
    .dk-vpop-sec-label {
      margin-top: 12px;
      height: 18.67px;
      line-height: 18.67px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      font-size: 11.33px;
      font-weight: 600;
      color: #9AA3BE;
    }
    .dk-vpop-stop-readout {
      color: #8AB4FF;
      font-size: 13.33px;
      font-weight: 700;
    }
    .dk-vpop-slider {
      position: relative;
      height: 29.33px;
      margin-top: 5.33px;
    }
    .dk-vpop-track {
      position: absolute;
      left: 8px;
      right: 8px;
      top: 12px;
      height: 5.33px;
      border-radius: 2.67px;
      background: #272E44;
    }
    .dk-vpop-fill {
      position: absolute;
      left: 8px;
      top: 12px;
      width: 0px;
      height: 5.33px;
      border-radius: 2.67px;
      background: linear-gradient(90deg, #5A6DF5 0%, #8AB4FF 100%);
    }
    .dk-vpop-ticks {
      position: absolute;
      left: 8px;
      right: 8px;
      top: 21.33px;
      display: flex;
      justify-content: space-between;
    }
    .dk-vpop-ticks i {
      display: block;
      width: 1.33px;
      height: 4.67px;
      border-radius: 0.67px;
      background: #485270;
    }
    .dk-vpop-thumb {
      position: absolute;
      left: 8px;
      top: 5.33px;
      width: 18.67px;
      height: 18.67px;
      margin-left: -9.33px;
      border-radius: 9.33px;
      background: #EFF2F8;
      border: 2.67px solid #5A6DF5;
      box-shadow: 0 2.67px 9.33px rgba(90, 109, 245, 0.55);
    }
    .dk-vpop-ends {
      display: flex;
      justify-content: space-between;
      font-size: 10px;
      color: #7D87A4;
      margin-top: 1.33px;
      padding: 0 2.67px;
    }
    .dk-vpop-div {
      height: 0.67px;
      background: rgba(255, 255, 255, 0.09);
      margin: 10.67px 0 8px;
    }
    .dk-vpop-row {
      height: 28px;
      border-radius: 6.67px;
      padding: 0 8px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      font-size: 12.67px;
      color: #D5DBEC;
    }
    .dk-vpop-row small {
      font-size: 10.67px;
      color: #7C86A4;
    }
    .dk-vpop-row.is-checked {
      color: #EFF2F8;
      font-weight: 600;
    }

    .dk-cam-rig{position:absolute;left:380px;top:216px;width:1160px;height:648px;transform-origin:580px 324px;will-change:transform}
    .dk-win{left:0;top:0;width:1160px;height:648px;border-radius:10px}
    .dk-side-wrap,.dk-side{width:240px;height:648px}.dk-side-hdr{width:240px;height:46px}
    .dk-sbr{height:28px;font-size:13.5px;margin-bottom:0}.dk-sbr svg,.dk-drv svg{width:18px;height:18px}
    .dk-sbr-left{gap:12px}.dk-side-list{padding-top:0}.dk-sb-div{margin:12px 10px}
    .dk-drv{height:34px;margin-bottom:0;padding-top:4px;padding-bottom:2px;gap:10px}
    .dk-drv-top{font-size:13.5px;line-height:20px}.dk-drv-chip{font-size:11px;padding:0 4px;border-radius:4px}
    .dk-drv-bar{height:3px;margin-top:1px}.dk-hdr{left:240px;height:46px;background:#0A0C15;gap:4px;padding:0 8px}
    .dk-hbtn{width:36px;height:36px}.dk-hdr svg{width:18px;height:18px}.dk-path{height:34px;font-size:14px;padding:0 12px;gap:8px;min-width:0}
    .dk-vbtn{width:66px;height:36px;gap:8px}.dk-wbs{gap:6px;margin-left:8px}.dk-wbtn{width:24px;height:24px;border-radius:12px}.dk-wbtn svg{width:14px;height:14px}
    .dk-content{left:240px;top:46px}.dk-bbar{height:46px}.dk-vpop{width:296px;right:96px;top:44px;padding:12px;border-radius:12px}
    .dk-vpop-btn{height:32px;font-size:13px;gap:4px}.dk-vpop-btn svg{width:16px;height:16px}.dk-vpop-sec-label{font-size:13px;margin-top:12px}
    .dk-vpop-stop-readout{font-size:14px}.dk-vpop-track,.dk-vpop-fill{height:4px;top:14px;left:8px}.dk-vpop-track{right:8px}
    .dk-vpop-thumb{width:16px;height:16px;top:8px;left:8px;margin-left:-8px;border:2px solid #5A6DF5}
    .dk-vpop-slider{height:28px}.dk-vpop-ticks{top:22px;left:8px;right:8px}.dk-vpop-ends{font-size:12px}
    .dk-vpop-row{height:28px;font-size:13.5px}.dk-vpop-row small{font-size:12px}
    .dk-cam-rig .dk-cursor{width:20px;height:24px;z-index:60;filter:drop-shadow(0 2px 2px #0008)}
    .dk-cam-rig .dk-cursor svg{width:20px;height:24px}
    .dk-details-head,.dk-detail-row{display:grid;grid-template-columns:minmax(180px,1fr) 108px 124px 124px;align-items:center;padding:0 12px;gap:12px}
    .dk-details-head{height:30px;background:#0A0C15;font-size:12px;color:#ADB6CC;border-bottom:1px solid #252936}
    .dk-detail-row{height:30px;font-size:14px;border-bottom:1px solid #252936}.dk-detail-name{display:flex;align-items:center;gap:8px;white-space:nowrap}
    .dk-detail-name svg{width:16px;height:16px}.dk-detail-size{font-size:13.5px;color:#8AB4FF;text-align:right}
    .dk-detail-row .meta{font-size:13px;color:#D1D6E2}.dk-detail-name bdi{font-weight:400}
    .dk-grid-item{position:absolute;display:flex;flex-direction:column;align-items:center;justify-content:flex-start;gap:8px;padding:8px 4px;color:#EFF2F8;font-size:13.5px;text-align:center}
    .dk-grid-item svg{flex:none}.dk-grid-item .name{max-width:100%;line-height:18px;overflow-wrap:anywhere}
  `;

  const SIDEBAR_ICONS = {
    Recent: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5V12l3.2 2"/>',
    "Just Made": '<path d="M12 3.2l1.8 5.6 5.6 1.8-5.6 1.8L12 18l-1.8-5.6-5.6-1.8 5.6-1.8z"/>',
    Starred: '<path d="m12 3.2 2.6 5.4 6 .8-4.3 4.2 1 6L12 16.8 6.7 19.6l1-6-4.3-4.2 6-.8z"/>',
    Home: '<path d="M3.5 11.5 12 4l8.5 7.5M6 10v9.5h12V10"/>',
    Desktop: '<rect x="3" y="4.5" width="18" height="11.5" rx="2"/><path d="M8.5 20h7M12 16v4"/>',
    Documents: '<path d="M6.5 3h7.5l4.5 4.5V19a2 2 0 0 1-2 2h-10a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z"/><path d="M9 12h6M9 16h6"/>',
    Downloads: '<path d="M12 4v11m-4-4 4 4 4-4M4.5 19.5h15"/>',
    Music: '<path d="M9.5 17.5V6l9.5-2v11.5"/><circle cx="7" cy="17.5" r="2.5"/><circle cx="16.5" cy="15.5" r="2.5"/>',
    Pictures: '<rect x="3" y="4.5" width="18" height="15" rx="2.2"/><circle cx="8.5" cy="9.5" r="1.5"/><path d="m4 17 5-5 4 4 2.5-2.5L20 17"/>',
    Videos: '<rect x="3" y="6" width="12.5" height="12" rx="2.2"/><path d="m15.5 10.5 5.5-3v9l-5.5-3"/>',
    Trash: '<path d="M4.5 6.5h15M9.5 6.5V4.2h5v2.3M6.5 6.5l1 13.5h9l1-13.5"/>',
    Drive: '<rect x="3.5" y="4.5" width="17" height="6" rx="1.8"/><rect x="3.5" y="13.5" width="17" height="6" rx="1.8"/><path d="M7 7.5h.1M7 16.5h.1"/>'
  };

  function ensureStyles() {
    if (typeof document === "undefined") return;
    if (!document.getElementById("dio-kit-styles")) {
      const style = document.createElement("style");
      style.id = "dio-kit-styles";
      style.textContent = SHARED_CSS + "\n" + DIO_CHROME_CSS;
      document.head.appendChild(style);
    }
  }

  function iconSVG(uid, size) {
    const s = size || 128;
    const p = uid || "dk";
    return (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="' + s + '" height="' + s + '">' +
        "<defs>" +
          '<radialGradient id="' + p + '-tile" gradientUnits="objectBoundingBox" cx="0.28" cy="0.18" r="1" gradientTransform="translate(0.28 0.18) scale(1.2 1) translate(-0.28 -0.18)">' +
            '<stop offset="0" stop-color="#1B2344"/><stop offset="0.7" stop-color="#070A14"/>' +
          "</radialGradient>" +
          '<linearGradient id="' + p + '-dio" gradientUnits="userSpaceOnUse" x1="50" y1="83" x2="206" y2="173">' +
            '<stop offset="0" stop-color="#67E8F9"/><stop offset="0.5" stop-color="#8B9CFF"/><stop offset="1" stop-color="#D8A6FF"/>' +
          "</linearGradient>" +
          '<filter id="' + p + '-glow" x="-100%" y="-100%" width="300%" height="300%"><feGaussianBlur stdDeviation="4"/></filter>' +
        "</defs>" +
        '<rect x="8" y="8" width="240" height="240" rx="55" fill="url(#' + p + '-tile)"/>' +
        '<rect x="8.5" y="8.5" width="239" height="239" rx="54.5" fill="none" stroke="#FFFFFF" stroke-opacity="0.14" stroke-width="1.5"/>' +
        '<g transform="translate(128 128) scale(1.1) translate(-128 -128)">' +
          '<path d="M62 76 H100 Q108 76 113 83 L118 90 H194 Q202 90 202 98 V172 Q202 180 194 180 H62 Q54 180 54 172 V84 Q54 76 62 76 Z" fill="url(#' + p + '-dio)"/>' +
          '<path d="M62 76 H100 Q108 76 113 83 L118 90 H194 Q202 90 202 98 V172 Q202 180 194 180 H62 Q54 180 54 172 V84 Q54 76 62 76 Z" fill="#0A0D1A" fill-opacity="0.16"/>' +
          '<rect x="54" y="104" width="148" height="76" rx="9" fill="url(#' + p + '-dio)"/>' +
          '<rect x="54" y="104" width="148" height="76" rx="9" fill="#FFFFFF" fill-opacity="0.14"/>' +
        "</g>" +
        '<g transform="translate(112.6 73)">' +
          '<circle r="11" fill="#FFFFFF" opacity="0.55" filter="url(#' + p + '-glow)"/>' +
          '<path d="M0-19L2-2L19 0L2 2L0 19L-2 2L-19 0L-2-2Z" fill="#FFFFFF"/>' +
          '<path d="M0-19L2-2L19 0L2 2L0 19L-2 2L-19 0L-2-2Z" transform="rotate(45) scale(.45)" fill="#FFFFFF" opacity="0.8"/>' +
          '<circle r="4" fill="#FFFFFF"/>' +
        "</g>" +
      "</svg>"
    );
  }

  function cursorSVG(darkMode) {
    const fill = darkMode === false ? "#0E1424" : "#FFFFFF";
    const stroke = darkMode === false ? "#FFFFFF" : "#070910";
    return (
      '<svg width="20" height="24" viewBox="0 0 36 42" fill="none">' +
        '<path d="M4 3L31 20L18.5 23L12.5 36.5L4 3Z" fill="' + fill + '" stroke="' + stroke + '" stroke-width="2.6" stroke-linejoin="round"/>' +
      "</svg>"
    );
  }

  function buildSinePath(w) {
    // Smooth 1.5-period sinusoidal wave spanning exact edge-to-edge gap (0 -> w), vertical excursion +/-22px
    const x1 = (w * 0.25).toFixed(1);
    const x2 = (w * 0.50).toFixed(1);
    const x3 = (w * 0.75).toFixed(1);
    const x4 = (w * 0.92).toFixed(1);
    return "M 0 32 C " + x1 + " 8, " + x2 + " 56, " + x3 + " 32 S " + x4 + " 20, " + w.toFixed(1) + " 32";
  }

  let spineSerial = 0;
  function buildSpineHTML(activeIdx, opts) {
    opts = opts || {};
    const forExit = !!opts.forExit;
    const activePill = PILLS[activeIdx];
    const startNum = activeIdx > 0 && !forExit ? PILLS[activeIdx - 1].num : activePill.num;

    const blurId = "dk-motion-" + (++spineSerial);
    const parts = [];
    parts.push('<div class="dk-spine-stage" data-dk-spine="true">');
    parts.push('  <div class="dk-studio-bg" data-layout-ignore="true"></div>');
    parts.push('  <div class="dk-studio-grid" data-layout-ignore="true"></div>');
    parts.push('  <div class="dk-spine-chrome" data-dk-chrome="true">');
    parts.push('    <div class="dk-toolkit">Toolkit</div>');
    parts.push('    <div class="dk-counter" data-dk-counter="true">' + startNum + ' / 08</div>');
    parts.push('  </div>');
    parts.push('<svg width="0" height="0"><defs><filter id="' + blurId + '" x="-20%" width="140%" y="-20%" height="140%"><feGaussianBlur data-dk-rail-blur="true" stdDeviation="0 0"/></filter></defs></svg>');
    parts.push('<div class="dk-rail-wrap" style="filter:url(#' + blurId + ')" data-layout-allow-overflow="true">');
    parts.push('    <div class="dk-rail" data-dk-rail="true">');

    // Sinusoidal links between pill i right edge and pill i+1 left edge (NEVER behind pill text!)
    for (let i = 0; i < PILLS.length - 1; i++) {
      const xStart = PILLS[i].right;
      const gapW = PILLS[i + 1].left - xStart;
      const d = buildSinePath(gapW);
      const isAlreadyDone = forExit ? true : i < activeIdx - 1;
      const isIncoming = !forExit && i === activeIdx - 1;
      const approxLen = Math.ceil(gapW * 1.32);

      parts.push(
        '<svg class="dk-link-svg" data-dk-link="' + i + '" style="left:' + xStart + 'px;width:' + gapW + 'px" viewBox="0 0 ' + gapW + ' 64" fill="none">' +
          '<path d="' + d + '" stroke="#9AA4C4" stroke-width="2.5" stroke-linecap="round"/>' +
          '<path class="dk-link-active" data-dk-link-active="' + i + '" data-len="' + approxLen + '" d="' + d + '" stroke="#5A6DF5" stroke-width="' + (isIncoming ? "3.5" : "2.5") + '" stroke-linecap="round" stroke-dasharray="' + approxLen + '" stroke-dashoffset="' + (isAlreadyDone ? "0" : approxLen) + '"/>' +
        "</svg>"
      );
    }

    // All 8 pills
    const checkSvg =
      '<span class="dk-pill-check"><svg width="30" height="30" viewBox="0 0 24 24" fill="none" stroke="#5A6DF5" stroke-width="3" stroke-linecap="round" stroke-linejoin="round"><path d="M20 6 9 17l-5-5"/></svg></span>';

    for (let i = 0; i < PILLS.length; i++) {
      const p = PILLS[i];
      const isCompleted = forExit ? i < activeIdx : i < activeIdx - 1;
      const isPrevActive = !forExit && activeIdx > 0 && i === activeIdx - 1;
      const isExitActive = forExit && i === activeIdx;

      const cls = isCompleted ? "dk-pill is-done" : "dk-pill";
      const showCheck = isCompleted || isPrevActive;
      const checkStyle = isPrevActive ? ' style="opacity:0;width:0;overflow:hidden;margin-right:-14px"' : "";

      parts.push(
        '<div class="' + cls + '" data-dk-pill="' + i + '" style="left:' + p.left + 'px;width:' + p.w + 'px">' +
          '<div class="dk-pill-done-bg" data-dk-done-bg="' + i + '"' + (isCompleted ? ' style="opacity:1"' : "") + "></div>" +
          '<div class="dk-pill-cobalt" data-dk-cobalt="' + i + '"' + (isPrevActive || isExitActive ? ' style="opacity:1"' : "") + "></div>" +
          '<div class="dk-pill-text" data-dk-text="' + i + '">' +
            (showCheck ? checkSvg.replace('<span class="dk-pill-check">', '<span class="dk-pill-check" data-dk-check="' + i + '"' + checkStyle + ">") : "") +
            "<span>" + p.label + "</span>" +
          "</div>" +
          '<div class="dk-pill-text-active" data-dk-text-act="' + i + '"' + (isPrevActive || isExitActive ? ' style="opacity:1"' : "") + ">" + p.label + "</div>" +
        "</div>"
      );
    }

    parts.push("    </div>");
    parts.push("  </div>");

    if (activePill.sub) {
      parts.push('  <div class="dk-pill-sub" data-dk-sub="true">' + activePill.sub + "</div>");
    }
    parts.push("</div>");
    return parts.join("\n");
  }

  function buildReturnWipeHTML() {
    return (
      '<div class="dk-return-wipe" data-dk-ret-wipe="true" data-layout-ignore="true">' +
        '<div class="dk-studio-bg"></div>' +
        '<div class="dk-studio-grid"></div>' +
      "</div>" +
      '<div class="dk-return-edge" data-dk-ret-edge="true" data-layout-ignore="true"></div>'
    );
  }

  function buildWipeEdgeHTML() {
    return '<div class="dk-wipe-edge" data-dk-wipe-edge="true" data-layout-ignore="true"></div>';
  }

  function animateSpineIntoUI(tl, root, activeIdx, opts) {
    const d = (opts && opts.spineDur) || (activeIdx === 7 ? 1.45 : 1.25);
    const q = s => root.querySelector(s), all = s => root.querySelectorAll(s);
    const rail=q('[data-dk-rail]'), prev=Math.max(0,activeIdx-1), target=PILLS[activeIdx];
    const pick=(name,i)=>q('[data-dk-'+name+'="'+i+'"]');
    const ui=q('[data-dk-ui]'), edge=q('[data-dk-wipe-edge]');
    gsap.set(rail,{x:CENTER_X-PILLS[prev].cx+(activeIdx===0?210:0)});
    gsap.set(ui,{clipPath:'inset(0px 1920px 0px 0px)'});
    gsap.set(pick('cobalt',activeIdx),{opacity:activeIdx===0?1:0});
    if(activeIdx>0)gsap.set(pick('text',prev),{opacity:0});
    if(activeIdx===0){gsap.set(pick('text',0),{opacity:0});gsap.set(pick('text-act',0),{opacity:1});}
    tl.to(rail,{x:CENTER_X-target.cx,duration:.26,ease:'power3.inOut'},.14);
    const blur=q('[data-dk-rail-blur]');
    tl.to(blur,{attr:{stdDeviation:'12 0'},duration:.13,ease:'power1.in'},.14);
    tl.to(blur,{attr:{stdDeviation:'0 0'},duration:.13,ease:'power1.out'},.27);
    if(activeIdx>0){
      tl.to(pick('link-active',prev),{attr:{'stroke-dashoffset':0},duration:.26},.14);
      tl.to([pick('cobalt',prev),pick('text-act',prev)],{opacity:0,duration:.06},.34);
      tl.to([pick('done-bg',prev),pick('text',prev)],{opacity:1,duration:.06},.34);
      tl.set(pick('check',prev),{opacity:1,width:34,marginRight:0},.34);
      tl.set(q('[data-dk-counter]'),{textContent:target.num+' / 08'},.34);
    }
    tl.to(pick('cobalt',activeIdx),{opacity:1,duration:.06},.34);
    tl.to(pick('text',activeIdx),{opacity:0,duration:.06},.34);
    tl.to(pick('text-act',activeIdx),{opacity:1,duration:.06},.34);
    tl.to(pick('pill',activeIdx),{y:-4,borderColor:'#5A6DF5',duration:.06,ease:'power2.out'},.34);
    const sub=q('[data-dk-sub]'); if(sub)tl.to(sub,{opacity:1,duration:.06},.34);
    tl.to(all('.dk-pill-text,.dk-pill-text-active,.dk-spine-chrome,.dk-pill-sub'),{opacity:0,duration:.02},d-.17);
    tl.to(ui,{clipPath:'inset(0px 0px 0px 0px)',duration:.15,ease:'power2.inOut'},d-.15);
    if(edge){tl.set(edge,{opacity:1,x:0},d-.15);tl.to(edge,{x:1920,duration:.15,ease:'power2.inOut'},d-.15);tl.set(edge,{opacity:0},d);}
    tl.set(q('[data-dk-spine]'),{visibility:'hidden'},d);
  }

  function animateReturnWipe(tl, root, endTime, dur) {
    const d = Math.min(dur || 0.15, 0.15);
    const retWipe = root.querySelector('[data-dk-ret-wipe="true"]');
    const retEdge = root.querySelector('[data-dk-ret-edge="true"]');
    if (!retWipe) return;

    const rw = { p: 0 };
    function syncRet() {
      const p = Math.max(0, Math.min(1, rw.p));
      const leftInset = Math.round((1 - p) * 1920);
      retWipe.style.clipPath = "inset(0px 0px 0px " + leftInset + "px)";
      if (retEdge) {
        if (p > 0.004 && p < 0.996) {
          retEdge.style.opacity = "1";
          retEdge.style.transform = "translateX(" + Math.round((1 - p) * 1920 - 2) + "px)";
        } else {
          retEdge.style.opacity = "0";
        }
      }
    }
    syncRet();
    tl.to(rw, {
      p: 1,
      duration: d,
      // Keep centered narrow windows visible through the last encoded 30fps frame.
      ease: "power1.in",
      onUpdate: syncRet
    }, endTime - d);
  }

  function buildSidebarHTML(opts) {
    opts = opts || {};
    const sel = opts.selected || "";
    const jmCount = opts.jmCount !== undefined ? opts.jmCount : 3;
    const trashCount = opts.trashCount !== undefined ? opts.trashCount : 6;
    const showGrowthChips = opts.showGrowthChips !== false;
    const drives = opts.drives || [
      { label: "Local Disk (C:)", base: 62, grow: showGrowthChips ? 16 : 0, chip: showGrowthChips ? "+38.8 GB" : "" },
      { label: "Shared (D:)", base: 42, grow: 0, chip: "" },
      { label: "Local Disk (E:)", base: 70, grow: showGrowthChips ? 12 : 0, chip: showGrowthChips ? "+14.2 GB" : "" },
      { label: "Local Disk (R:)", base: 76, grow: 0, chip: "" }
    ];

    const places = [
      "Recent",
      "Just Made",
      "Starred",
      "Home",
      "Desktop",
      "Documents",
      "Downloads",
      "Music",
      "Pictures",
      "Videos",
      "Trash"
    ];

    const out = [];
    out.push('<div class="dk-side-hdr">');
    out.push('  <div class="dk-side-menu-btn' + (opts.menuActive ? " is-active" : "") + '">');
    out.push('    <svg width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="#AEB6CC" stroke-width="1.8" stroke-linecap="round"><path d="M4 7h16M4 12h16M4 17h16"/></svg>');
    out.push("  </div>");
    out.push("</div>");
    out.push('<div class="dk-side-list">');
    places.forEach(function (name) {
      const isSel = sel === name;
      let badge = "";
      if (name === "Just Made" && jmCount !== null) badge = '<span class="dk-sb-cnt" data-dk-jm-cnt="true">' + jmCount + "</span>";
      if (name === "Trash" && trashCount !== null) badge = '<span class="dk-sb-cnt">' + trashCount + "</span>";
      out.push(
        '<div class="dk-sbr' + (isSel ? " sel" : "") + '" data-dk-sbr="' + name + '">' +
          '<span class="dk-sbr-left"><svg viewBox="0 0 24 24">' + SIDEBAR_ICONS[name] + "</svg><span>" + name + "</span></span>" +
          badge +
        "</div>"
      );
    });
    out.push("</div>");
    out.push('<div class="dk-sb-div"></div>');

    drives.forEach(function (d) {
      const isSel = sel === d.label;
      out.push(
        '<div class="dk-drv' + (isSel ? " sel" : "") + '" data-dk-drv="' + d.label + '">' +
          '<svg viewBox="0 0 24 24">' + SIDEBAR_ICONS.Drive + "</svg>" +
          '<div class="dk-drv-body">' +
            '<div class="dk-drv-top"><span>' + d.label + "</span>" + (d.chip ? '<span class="dk-drv-chip">' + d.chip + "</span>" : "") + "</div>" +
            '<div class="dk-drv-bar">' +
              '<div class="dk-drv-fill" style="width:' + d.base + '%"></div>' +
              (d.grow ? '<div class="dk-drv-grow" style="left:' + d.base + "%;width:" + d.grow + '%"></div>' : "") +
            "</div>" +
          "</div>" +
        "</div>"
      );
    });

    out.push(
      '<div class="dk-other-loc">' +
        '<svg viewBox="0 0 24 24"><path d="M12 5v14M5 12h14"/></svg><span>Other Locations</span>' +
      "</div>"
    );
    return out.join("\n");
  }

  function buildHeaderHTML(opts) {
    opts = opts || {};
    const segs = opts.pathSegments || ["R:", "Work"];
    const viewMode = opts.viewMode || "grid"; // "grid" | "list" | "tree"

    const pathHtml = segs
      .map(function (seg, idx) {
        const isLast = idx === segs.length - 1;
        const label = isLast ? "<b>" + seg + "</b>" : "<span>" + seg + "</span>";
        const sep = isLast
          ? ""
          : '<span class="dk-psep"><svg width="12" height="12" viewBox="0 0 16 16"><path d="M6 3.5 10.5 8 6 12.5"/></svg></span>';
        return label + sep;
      })
      .join("");

    const gridIcon =
      '<svg class="dk-vi-grid" width="18" height="18" viewBox="0 0 24 24" style="display:' + (viewMode === "grid" ? "block" : "none") + '"><rect x="4" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.4"/></svg>';
    const listIcon =
      '<svg class="dk-vi-list" width="18" height="18" viewBox="0 0 24 24" style="display:' + (viewMode === "list" ? "block" : "none") + '"><path d="M5 7h14M5 12h14M5 17h14"/></svg>';
    const treeIcon =
      '<svg class="dk-vi-tree" width="18" height="18" viewBox="0 0 24 24" style="display:' + (viewMode === "tree" ? "block" : "none") + '"><rect x="3.5" y="4" width="9" height="16" rx="1.5"/><rect x="15" y="4" width="5.5" height="7" rx="1.2"/><rect x="15" y="13.5" width="5.5" height="6.5" rx="1.2"/></svg>';

    return (
      '<div class="dk-hbtn" data-dk-hsb="true" style="display:none"><svg width="18" height="18" viewBox="0 0 24 24"><rect x="3.5" y="4.5" width="17" height="15" rx="2.5"/><path d="M9 4.5v15"/></svg></div>' +
      '<div class="dk-hbtn dim" data-dk-hback="true"><svg width="18" height="18" viewBox="0 0 24 24"><path d="M15 6 9 12l6 6"/></svg></div>' +
      '<div class="dk-hbtn dim" data-dk-hfwd="true"><svg width="18" height="18" viewBox="0 0 24 24"><path d="M9 6 15 12l-6 6"/></svg></div>' +
      '<div class="dk-path" data-dk-path="true">' + pathHtml + "</div>" +
      '<div class="dk-hsp"></div>' +
      '<div class="dk-hbtn" data-dk-hsearch="true"><svg width="18" height="18" viewBox="0 0 24 24"><circle cx="10.5" cy="10.5" r="6"/><path d="m15.2 15.2 4.8 4.8"/></svg></div>' +
      '<div class="dk-hbtn" data-dk-hmenu="true" style="display:none"><svg width="18" height="18" viewBox="0 0 24 24"><path d="M4 7h16M4 12h16M4 17h16"/></svg></div>' +
      '<div class="dk-vbtn' + (opts.vbtnOpen ? " is-open" : "") + '" data-dk-vbtn="true">' +
        gridIcon + listIcon + treeIcon +
        '<svg width="12" height="12" viewBox="0 0 16 16"><path d="m4 6 4 4 4-4"/></svg>' +
      "</div>" +
      '<div class="dk-wbs">' +
        '<div class="dk-wbtn"><svg viewBox="0 0 24 24"><path d="M6.5 14h11"/></svg></div>' +
        '<div class="dk-wbtn"><svg viewBox="0 0 24 24"><rect x="7" y="7" width="10" height="10" rx="1.6"/></svg></div>' +
        '<div class="dk-wbtn"><svg viewBox="0 0 24 24" style="stroke-width:1.5"><path d="M7.5 7.5 16.5 16.5M16.5 7.5 7.5 16.5"/></svg></div>' +
      "</div>"
    );
  }

  function buildViewOptionsPopoverHTML(opts) {
    opts = opts || {};
    const activeTab = opts.activeTab || "list"; // "grid" | "list" | "tree"
    const stopLabel = opts.stopLabel || "Details";
    return (
      '<div class="dk-vpop" data-dk-vpop="true">' +
        '<div class="dk-vpop-seg">' +
          '<div class="dk-vpop-btn' + (activeTab === "grid" ? " sel" : "") + '" data-dk-vtab="grid">' +
            '<svg viewBox="0 0 24 24"><rect x="4" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.4"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.4"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.4"/></svg>' +
            "<span>Grid</span>" +
          "</div>" +
          '<div class="dk-vpop-btn' + (activeTab === "list" ? " sel" : "") + '" data-dk-vtab="list">' +
            '<svg viewBox="0 0 24 24"><path d="M5 7h14M5 12h14M5 17h14"/></svg>' +
            "<span>List</span>" +
          "</div>" +
          '<div class="dk-vpop-btn' + (activeTab === "tree" ? " sel" : "") + '" data-dk-vtab="tree">' +
            '<svg viewBox="0 0 24 24"><rect x="3.5" y="4" width="9" height="16" rx="1.5"/><rect x="15" y="4" width="5.5" height="7" rx="1.2"/><rect x="15" y="13.5" width="5.5" height="6.5" rx="1.2"/></svg>' +
            "<span>Disk Tree</span>" +
          "</div>" +
        "</div>" +
        '<div class="dk-vpop-sec-label">' +
          "<span>View size</span>" +
          '<span class="dk-vpop-stop-readout" data-dk-stop-readout="true">' + stopLabel + "</span>" +
        "</div>" +
        '<div class="dk-vpop-slider" data-dk-slider="true">' +
          '<div class="dk-vpop-track"></div>' +
          '<div class="dk-vpop-fill" data-dk-slider-fill="true"></div>' +
          '<div class="dk-vpop-ticks"><i></i><i></i><i></i><i></i><i></i><i></i></div>' +
          '<div class="dk-vpop-thumb" data-dk-slider-thumb="true"></div>' +
        "</div>" +
        '<div class="dk-vpop-ends"><span>Details</span><span>Extra large</span></div>' +
        '<div class="dk-vpop-div"></div>' +
        '<div class="dk-vpop-row is-checked"><span>Sort by Name</span><small>\u2713</small></div>' +
        '<div class="dk-vpop-row"><span>Sort by Size</span><small></small></div>' +
        '<div class="dk-vpop-row"><span>Show Hidden Files</span><small>Ctrl+H</small></div>' +
      "</div>"
    );
  }

  // Reusable clean Dio file icons matching grid-dark.png and list-sizes-dark.png
  const LINE_PATHS = {
    folder: '<path d="M20 20a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.9a2 2 0 0 1-1.69-.9L9.6 3.9A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2Z"/>',
    image: '<rect width="18" height="18" x="3" y="3" rx="2" ry="2"/><circle cx="9" cy="9" r="2"/><path d="m21 15-3.086-3.086a2 2 0 0 0-2.828 0L6 21"/>',
    archive: '<rect width="20" height="5" x="2" y="3" rx="1"/><path d="M4 8v11a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8"/><path d="M10 12h4"/>',
    sheet: '<rect width="18" height="18" x="3" y="3" rx="2"/><path d="M3 9h18"/><path d="M3 15h18"/><path d="M9 3v18"/><path d="M15 3v18"/>',
    text: '<path d="M6 22a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h8a2.4 2.4 0 0 1 1.704.706l3.588 3.588A2.4 2.4 0 0 1 20 8v12a2 2 0 0 1-2 2z"/><path d="M14 2v5a1 1 0 0 0 1 1h5"/><path d="M10 9H8"/><path d="M16 13H8"/><path d="M16 17H8"/>',
    file: '<path d="M6 22a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h8a2.4 2.4 0 0 1 1.704.706l3.588 3.588A2.4 2.4 0 0 1 20 8v12a2 2 0 0 1-2 2z"/><path d="M14 2v5a1 1 0 0 0 1 1h5"/>'
  };
  const EXT_KIND = {
    ZIP: ["archive", "#FBBF24"],
    XLSX: ["sheet", "#5EEAD4"],
    DOCX: ["text", "#FC909E"],
    PDF: ["text", "#FC909E"],
    PPTX: ["text", "#FC909E"],
    PNG: ["image", "#4ADE80"],
    MD: ["text", "#B1B8CF"],
    TXT: ["text", "#B1B8CF"],
    LNK: ["file", "#B1B8CF"]
  };

  function fileLineSvg(it) {
    const k = it.k === "folder" ? ["folder", "#8AB4FF"] : it.k === "img" ? ["image", "#4ADE80"] : (EXT_KIND[it.ext] || ["file", "#B1B8CF"]);
    return '<svg viewBox="0 0 24 24" fill="none" stroke="' + k[1] + '" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">' + LINE_PATHS[k[0]] + "</svg>";
  }

  function fileTileSvg(it, uid) {
    if (it.k === "folder") {
      return (
        '<svg viewBox="0 0 64 64">' +
          '<path d="M5 15a5 5 0 0 1 5-5h14a5 5 0 0 1 4 2l3 4h23a5 5 0 0 1 5 5v28a5 5 0 0 1-5 5H10a5 5 0 0 1-5-5z" fill="#7EA6F4"/>' +
          '<rect x="5" y="21" width="54" height="33" rx="5" fill="#9BBFFF"/>' +
        "</svg>"
      );
    }
    if (it.k === "img") {
      const gid = "dkig-" + uid;
      return (
        '<svg viewBox="0 0 64 64">' +
          '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="0" y2="1">' +
            '<stop offset="0" stop-color="' + it.g[0] + '"/><stop offset="1" stop-color="' + it.g[1] + '"/>' +
          "</linearGradient></defs>" +
          '<rect x="5" y="13" width="54" height="40" rx="6" fill="url(#' + gid + ')"/>' +
          '<circle cx="33" cy="25" r="3.6" fill="#FFE9A8"/>' +
          '<path d="M5 44l10-10 8 6 10-8 12 9 14-6v12a6 6 0 0 1-6 6H11a6 6 0 0 1-6-6z" fill="#182C36" opacity="0.86"/>' +
        "</svg>"
      );
    }
    return (
      '<svg viewBox="0 0 64 64">' +
        '<path d="M15 5h23l13 13v37a4 4 0 0 1-4 4H15a4 4 0 0 1-4-4V9a4 4 0 0 1 4-4z" fill="#181C29" stroke="#30374D" stroke-width="1.6"/>' +
        '<path d="M38 5v9a4 4 0 0 0 4 4h9z" fill="#30374D"/>' +
        '<rect x="18" y="22" width="12" height="2.2" rx="1.1" fill="#3F4760"/>' +
        '<text x="31" y="43" text-anchor="middle" font-family="Segoe UI Variable, DM Sans, sans-serif" font-weight="600" font-size="10.5" fill="' + (it.c || "#B1B8CF") + '">' + (it.ext || "FILE") + "</text>" +
      "</svg>"
    );
  }

  function fileSmallSvg(it, uid) {
    if (it.k === "folder") {
      return (
        '<svg viewBox="0 0 64 64">' +
          '<path d="M4 11H21a8 8 0 0 1 7 5v2H4z" fill="#7EA6F4"/>' +
          '<rect x="4" y="16" width="56" height="36" rx="5" fill="#9BBFFF"/>' +
        "</svg>"
      );
    }
    if (it.k === "img") return fileTileSvg(it, uid + "s");
    const tone = (EXT_KIND[it.ext] && EXT_KIND[it.ext][1]) || "#B1B8CF";
    return (
      '<svg viewBox="0 0 64 64">' +
        '<path d="M11 4h31l12 12v44H11z" fill="#171B27" stroke="#A6B0CA" stroke-width="4.5"/>' +
        '<path d="M42 4v12h12z" fill="' + tone + '" stroke="#A6B0CA" stroke-width="4.5"/>' +
      "</svg>"
    );
  }

  const WORK_ITEMS = [
    { n: "Budget", k: "folder", sz: "122.9 kB", m: "10:22", t: "Folder" },
    { n: "Holiday Photos", k: "folder", sz: "531.6 kB", m: "10:22", t: "Folder" },
    { n: "Invoices", k: "folder", sz: "417.8 kB", m: "10:30", t: "Folder" },
    { n: "Music", k: "folder", sz: "15.4 MB", m: "10:22", t: "Folder" },
    { n: "Reports", k: "folder", sz: "2.4 MB", m: "10:22", t: "Folder" },
    { n: "Screenshots", k: "folder", sz: "263.9 kB", m: "10:22", t: "Folder" },
    { n: "\u0633\u0641\u0631 \u06f1\u06f4\u06f0\u06f4", k: "folder", sz: "177.2 kB", m: "10:22", t: "Folder" },
    { n: "\u06af\u0632\u0627\u0631\u0634\u200c\u0647\u0627", k: "folder", sz: "17 bytes", m: "10:24", t: "Folder" },
    { n: "Archive.zip", k: "doc", ext: "ZIP", c: "#E4B23A", sz: "3.9 MB", m: "10:22", t: "Archive" },
    { n: "Budget overview.xlsx", k: "doc", ext: "XLSX", c: "#4ED9B2", sz: "42.0 kB", m: "10:22", t: "Spreadsheet" },
    { n: "Contract draft.docx", k: "doc", ext: "DOCX", c: "#F7879E", sz: "65.5 kB", m: "10:22", t: "Document" },
    { n: "Harbour.jpg", k: "img", g: ["#EE7186", "#1F3B47"], sz: "42.1 kB", m: "10:24", t: "Image" },
    { n: "Hills.jpg", k: "img", g: ["#A6D04C", "#244B3B"], sz: "45.1 kB", m: "10:24", t: "Image" },
    { n: "Ideas.md", k: "doc", ext: "MD", c: "#B1B8CF", sz: "34 bytes", m: "10:22", t: "Text" },
    { n: "Lake.jpg", k: "img", g: ["#F4A85A", "#29505B"], sz: "45.5 kB", m: "10:24", t: "Image" },
    { n: "Latest Report.lnk", k: "doc", ext: "LNK", c: "#B1B8CF", sz: "686 bytes", m: "10:24", t: "File" },
    { n: "Logo.png", k: "doc", ext: "PNG", c: "#54E09F", sz: "92.2 kB", m: "10:22", t: "Image" },
    { n: "Meeting notes.txt", k: "doc", ext: "TXT", c: "#B1B8CF", sz: "4.8 kB", m: "10:24", t: "Text" },
    { n: "Notes to self.txt", k: "doc", ext: "TXT", c: "#B1B8CF", sz: "1.9 kB", m: "10:22", t: "Text" },
    { n: "Poster.pdf", k: "doc", ext: "PDF", c: "#F7879E", sz: "1.8 MB", m: "10:22", t: "Document" },
    { n: "Presentation.pptx", k: "doc", ext: "PPTX", c: "#F4997A", sz: "6.4 MB", m: "10:22", t: "Document" },
    { n: "Shopping list.txt", k: "doc", ext: "TXT", c: "#B1B8CF", sz: "512 bytes", m: "10:22", t: "Text" },
    { n: "Sunset.jpg", k: "img", g: ["#62B4DC", "#2A4651"], sz: "58.4 kB", m: "10:24", t: "Image" }
  ];


  function buildCamRig(innerHTML, opts) {
    opts=opts||{};
    return '<div class="dk-mat"></div><div class="dk-cam-rig" data-dk-cam="true"><div class="dk-win">'+
      '<div class="dk-side-wrap"><div class="dk-side">'+buildSidebarHTML(opts)+'</div></div>'+
      '<div class="dk-hdr">'+buildHeaderHTML(opts)+'</div><div class="dk-content">'+innerHTML+'</div>'+
      (opts.overlayHTML||'')+'<div class="dk-bbar">'+buildHeaderHTML({pathSegments:[]})+'</div></div>'+
      '<div class="dk-cursor">'+cursorSVG(true)+'</div></div>';
  }
  function cameraVars(opts) {
    opts=opts||{}; const scale=opts.scale||1.52;
    return {scale:scale,x:opts.x!==undefined?opts.x:(580-(opts.focusX===undefined?580:opts.focusX))*scale,
      y:opts.y!==undefined?opts.y:(324-(opts.focusY===undefined?324:opts.focusY))*scale};
  }
  function setCam(root,opts){const rig=root.matches&&root.matches('.dk-cam-rig')?root:root.querySelector('.dk-cam-rig');gsap.set(rig,cameraVars(opts));return rig;}
  function tweenCam(tl,root,opts,at,duration){const rig=root.matches&&root.matches('.dk-cam-rig')?root:root.querySelector('.dk-cam-rig');return tl.to(rig,Object.assign(cameraVars(opts),{duration:duration===undefined?.30:duration,ease:'power3.inOut'}),at);}
  function buildDetailsHTML(items){return '<div class="dk-details-head"><span>Name ↑</span><span style="text-align:right">Size</span><span>Modified</span><span>Type</span></div>'+(items||WORK_ITEMS).map(it=>
    '<div class="dk-detail-row"><span class="dk-detail-name">'+fileLineSvg(it)+'<bdi>'+it.n+'</bdi></span><span class="dk-detail-size">'+it.sz+'</span><span class="meta">'+it.m+'</span><span class="meta">'+it.t+'</span></div>').join('');}

  global.DioKit = {
    buildCamRig, setCam, tweenCam, cameraVars, buildDetailsHTML,
    SPACING: SPACING,
    CENTER_X: CENTER_X,
    RAIL_CENTER_Y: RAIL_CENTER_Y,
    PILL_H: PILL_H,
    PILLS: PILLS,
    WORK_ITEMS: WORK_ITEMS,
    SHARED_CSS: SHARED_CSS,
    DIO_CHROME_CSS: DIO_CHROME_CSS,
    SIDEBAR_ICONS: SIDEBAR_ICONS,
    ensureStyles: ensureStyles,
    iconSVG: iconSVG,
    cursorSVG: cursorSVG,
    buildSinePath: buildSinePath,
    buildSpineHTML: buildSpineHTML,
    buildReturnWipeHTML: buildReturnWipeHTML,
    buildWipeEdgeHTML: buildWipeEdgeHTML,
    animateSpineIntoUI: animateSpineIntoUI,
    animateReturnWipe: animateReturnWipe,
    buildSidebarHTML: buildSidebarHTML,
    buildHeaderHTML: buildHeaderHTML,
    buildViewOptionsPopoverHTML: buildViewOptionsPopoverHTML,
    fileLineSvg: fileLineSvg,
    fileTileSvg: fileTileSvg,
    fileSmallSvg: fileSmallSvg
  };
})(window);
