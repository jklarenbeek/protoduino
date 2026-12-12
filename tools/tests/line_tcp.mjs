// Run with node tools/tests/line_tcp.mjs. No firmware or serial device needed.
import assert from 'node:assert/strict';
import { once } from 'node:events';
import { createServer } from 'node:net';
import test from 'node:test';
import { openLine } from '../lib/line.mjs';

test('loopback UART preserves binary frames and observes peer shutdown', { timeout: 5000 }, async (t) => {
  const request = Buffer.from([0x00, 0x0d, 0xff, 0x80]);
  const server = createServer((peer) => {
    peer.write('>');
    let received = Buffer.alloc(0);
    peer.on('data', (data) => {
      received = Buffer.concat([received, data]);
      if (received.length >= request.length) peer.end(received);
    });
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => server.close());
  const line = await openLine({ port: 'tcp://127.0.0.1:' + server.address().port });
  t.after(() => line.close());
  assert.equal(await line.byte(1), 0x3e);
  line.write('\0\r');
  line.write(request.subarray(2));
  for (const byte of request) assert.equal(await line.byte(1), byte);
  assert.equal(await line.byte(20), -1);
  assert.throws(() => line.signal('SIGUSR1'), /reset/);
});

test('rejects invalid endpoints before connecting', async () => {
  for (const address of ['127.0.0.1:0', '127.0.0.1:65536', 'localhost', '127.0.0.1:4000/path', 'example.org:4000'])
    await assert.rejects(openLine({ port: 'tcp://' + address }), /use tcp:/);
});
