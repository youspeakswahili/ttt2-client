# A pretend home router for the client's UPnP code: SSDP answer, description, the WAN service's commands.
import socket, struct, sys, threading, re, http.server, json, time
ip = sys.argv[1]; mode = sys.argv[2] if len(sys.argv) > 2 else 'plain'; extip = sys.argv[3] if len(sys.argv) > 3 else '203.0.113.7'
log = []
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1' if mode == 'keepalive' else 'HTTP/1.0'
    def log_message(self, *a): pass
    def send(self, code, body):
        b = body.encode(); self.send_response(code); self.send_header('Content-Type', 'text/xml'); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        log.append('GET ' + self.path)
        if self.path != '/desc.xml': return self.send(404, '')
        ctl = ('http://%s:%d/ctl' % (ip, port)) if mode == 'absolute' else 'ctl' if mode == 'relative' else '/ctl'
        self.send(200, '<?xml version="1.0"?><root><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType><deviceList><device><serviceList>'
                       '<service><serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType><controlURL>/common</controlURL></service></serviceList><deviceList><device><serviceList>'
                       '<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><serviceId>x</serviceId><controlURL>%s</controlURL><eventSubURL>/evt</eventSubURL></service>'
                       '</serviceList></device></deviceList></device></deviceList></device></root>' % ctl)
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode()
        action = self.headers.get('SOAPAction', '').strip('"').split('#')[-1]
        f = lambda t: (re.search('<%s>(.*?)</%s>' % (t, t), body) or [None, ''])[1]
        log.append('%s %s ext=%s int=%s client=%s lease=%s proto=%s' % (self.path, action, f('NewExternalPort'), f('NewInternalPort'), f('NewInternalClient'), f('NewLeaseDuration'), f('NewProtocol')))
        err = None
        if self.path != '/ctl': return self.send(404, '')
        if action == 'AddPortMapping':
            if mode == 'permanent' and f('NewLeaseDuration') != '0': err = 725
            if mode == 'taken' and f('NewExternalPort') in ('27621', '27622'): err = 718
            if mode == 'refuse': err = 501
            if f('NewProtocol') != 'UDP' or f('NewInternalClient') != ip: err = 402
        if err: return self.send(500, '<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>%d</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>' % err)
        extra = '<NewExternalIPAddress>%s</NewExternalIPAddress>' % extip if action == 'GetExternalIPAddress' else ''
        self.send(200, '<s:Envelope><s:Body><u:%sResponse>%s</u:%sResponse></s:Body></s:Envelope>' % (action, extra, action))
srv = http.server.ThreadingHTTPServer((ip, 0), H); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); u.bind(('', 1900))
u.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton('239.255.255.250') + socket.inet_aton(ip))
u.settimeout(float(sys.argv[4]) if len(sys.argv) > 4 else 8)
end = time.time() + u.gettimeout(); n = 0
while time.time() < end:
    try: d, a = u.recvfrom(2048)
    except socket.timeout: break
    if b'M-SEARCH' in d and mode != 'silent':
        n += 1
        loc = 'http://198.51.100.9:80/desc.xml' if mode == 'elsewhere' else 'http://%s:%d/desc.xml' % (ip, port)
        u.sendto(('HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: x\r\nLocation: %s\r\nSERVER: test\r\n\r\n' % loc).encode(), a)
print('searches answered: %d' % n); print('\n'.join(log))
