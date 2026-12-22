const { app, BrowserWindow } = require('electron');
app.whenReady().then(async () => {
  const w = new BrowserWindow({
    show: true, webPreferences: { sandbox: true, contextIsolation: true, nodeIntegration: false }
  });
  await w.loadURL('data:text/html,<title>Orux Electron OK</title><h1>Orux Electron OK</h1>');
  const result = await w.webContents.executeJavaScript("document.title === 'Orux Electron OK' && typeof require === 'undefined'");
  if (!result || !w.webContents.getOSProcessId()) throw new Error('renderer verification failed');
  console.log('ELECTRON_OK');
  app.exit(0);
}).catch(error => { console.error(error); app.exit(1); });
