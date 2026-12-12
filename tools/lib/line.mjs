// line.mjs - the serial line to a protoduino system: a port of this
// computer, a local Protosim TCP listener, or a pseudo terminal.
import { execFileSync, spawn } from 'node:child_process';
import { once } from 'node:events';
import fs from 'node:fs';
import { createConnection } from 'node:net';

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

// options: port, baud, sim ("<protosim> <firmware> [options]"), simLog (file for what protosim prints)
// Throws an Error with a plain message.
export async function openLine({ port, baud, sim, simLog }) {
  let child = null;

  if (sim) {
    // protosim makes a pseudo terminal for the line and links it here
    const link = '/tmp/simavr-uart0';
    fs.rmSync(link, { force: true });
    const [command, ...rest] = sim.split(/\s+/).filter(Boolean);
    const log = simLog ? fs.openSync(simLog, 'w') : 'ignore';
    child = spawn(command, rest, { stdio: ['ignore', log, log] });
    let failed = null;
    child.on('error', (error) => { failed = error; });
    for (let i = 0; i < 100 && !fs.existsSync(link) && !failed; i++) await sleep(50);
    if (failed) throw new Error(`cannot start ${command}: ${failed.message}`);
    if (!fs.existsSync(link)) { child.kill(); throw new Error('protosim did not open its serial line'); }
    await sleep(200);
    port = fs.realpathSync(link);
    baud = null; // a pseudo terminal has no rate
  }
  let fd, socket;
  if (port.startsWith('tcp://')) {
    // The Windows bridge speaks raw bytes. Do not send Telnet negotiation
    // or change the UART baud rate configured by the firmware.
    const match = /^tcp:\/\/(?:127\.0\.0\.1|localhost):([0-9]{1,5})$/.exec(port);
    if (!match || Number(match[1]) < 1 || Number(match[1]) > 65535)
      throw new Error('use tcp://127.0.0.1:<port> with the port printed by Protosim');
    socket = createConnection({ host: '127.0.0.1', port: Number(match[1]), noDelay: true });
    await once(socket, 'connect');
  } else {
    try {
      const flag = process.platform === 'darwin' ? '-f' : '-F';
      execFileSync('stty', [flag, port, ...(baud ? [String(baud)] : []), 'raw', '-echo'], { stdio: 'ignore' });
      fd = fs.openSync(port, fs.constants.O_RDWR | fs.constants.O_NOCTTY);
    } catch (error) {
      if (child) child.kill();
      throw new Error(`cannot set up ${port}: ${error.message}`);
    }
  }

  const line = {
    child,
    simulated: Boolean(sim),
    ended: false,
    pending: Buffer.alloc(0), // received, not yet looked at
    waiting: null,

    write(data) {
      const bytes = typeof data === 'string' ? Buffer.from(data, 'latin1') : data;
      if (socket) socket.write(bytes);
      else fs.writeSync(fd, bytes);
    },

    // true when something arrived within ms
    arrived(ms) {
      return new Promise((resolve) => {
        const timer = setTimeout(() => { line.waiting = null; resolve(false); }, ms);
        line.waiting = () => { clearTimeout(timer); line.waiting = null; resolve(true); };
      });
    },

    // the next byte, or -1 when none arrives within the time
    async byte(seconds) {
      const end = Date.now() + seconds * 1000;
      while (line.pending.length === 0) {
        if (line.ended) return -1;
        const left = end - Date.now();
        if (left <= 0) return -1;
        await line.arrived(Math.min(left, 50));
      }
      const value = line.pending[0];
      line.pending = line.pending.subarray(1);
      return value;
    },

    // everything received so far
    take() {
      const data = line.pending;
      line.pending = Buffer.alloc(0);
      return data;
    },

    signal(name) {
      if (!child) throw new Error('only protosim can be reset from here');
      child.kill(name);
    },

    close() {
      if (socket) socket.end();
      if (child) child.kill();
      child = null;
    },
  };

  const input = socket ?? fs.createReadStream(null, { fd, autoClose: false, highWaterMark: 256 });
  input
    .on('data', (data) => {
      line.pending = Buffer.concat([line.pending, data]);
      if (line.waiting) line.waiting();
    })
    .on('error', () => {});

  if (socket) socket.on('close', () => {
    line.ended = true;
    if (line.waiting) line.waiting();
  });

  return line;
}
