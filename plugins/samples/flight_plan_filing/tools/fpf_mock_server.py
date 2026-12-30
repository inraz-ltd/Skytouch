"""A stand-in for the flight plan services, to try the plugins without an account: NOTHING IS FILED ANYWHERE.

    python fpf_mock_server.py [port]        (default 8099, this computer only)

Settings / Plugins, "Send flight plans to" Test, "Test address":
    template    http://127.0.0.1:8099/template
    FAA         http://127.0.0.1:8099/faa/rest
    Europe      http://127.0.0.1:8099/nm            (its "Its owner" setting: example.com)
    Australia   http://127.0.0.1:8099/naips         (its "Source" setting: any name)
    autorouter  http://127.0.0.1:8099/autorouter    (Test only checks: to try the filing, "Operational" with this same
                                                     address as "Operational address". Then nothing is filed either)
Account (template, FAA, Australia, autorouter): user "test", password "test1234".

The answer follows the aircraft identification, to see every case:
    ...REJ   rejected with a reason       ...MAN   waiting for a person (Europe, Australia, autorouter)
    ...ERR   HTTP 500, no clear answer    ...DROP  the connection is cut without an answer
    ...SLOW  the answer comes after 5 s   anything else: accepted
autorouter also: ...DUP already filed, ...LOST filed but not stored (HTTP 500 PERSIST_FAILED), ...OFF EUROCONTROL not reached,
...EXP the token is refused once, ...BUSY the router is at capacity.
Every request is printed (without the account) and checked for the fields the service asks for.
"""
import base64
import json
import re
import sys
import time
import urllib.parse
import uuid
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

USER, PASSWORD = 'test', 'test1234'
FFICE, FX = '{http://www.fixm.aero/app/ffice/1.1}', '{http://www.fixm.aero/flight/4.3}'
NP, SOAP = '{http://www.airservicesaustralia.com/naips/xsd}', '{http://schemas.xmlsoap.org/soap/envelope/}'
filed = {}          # FAA: number -> "PROPOSED" / "ACTIVE" / "CLOSED" / "CANCELLED"
last = {}           # the last request (GET /last: for a test)
log = []            # every request since GET /log was last asked: [method, path, body]
tokens = {}         # autorouter: token -> valid
routes = {}         # autorouter: route -> what was stored
plans = {}          # autorouter: flight plan number -> its record

# the patterns of the FAA's WebService.xml
FAA = {
    'flightRules': r'VFR|IFR', 'aircraftIdentifier': r'[A-Z0-9]{2,7}', 'departure': r'[A-Z0-9]{2,5}.*', 'destination': r'[A-Z0-9]{2,5}.*',
    'departureInstant': r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.0', 'flightDuration': r'PT\d{1,2}H[0-5]?\d?M', 'route': r'.{2,558}',
    'aircraftType': r'[A-Z][A-Z0-9]{1,3}', 'aircraftEquipment': r'[A-Z1-9]{1,64}', 'surveillanceEquipment': r'[A-Z1-9]{1,25}',
    'fuelOnBoard': r'PT\d{1,2}H[0-5]?\d?M', 'pilotData': r'.{1,200}'}
FAA_OPTIONAL = {
    'otherInfo': r'[a-zA-Z0-9/\s.]{0,600}', 'typeOfFlight': r'[GMNSDX]', 'wakeTurbulence': r'LIGHT|MEDIUM|HEAVY', 'numberOfAircraft': r'[1-9]\d?',
    'peopleOnBoardExtended': r'[0-9A-Z\\ ]{1,30}', 'aircraftColorExtended': r'[0-9a-zA-Z: ]{0,500}', 'radios': r'[A-Z]{1,3}', 'survival': r'[A-Z]{1,4}',
    'jackets': r'[A-Z]{1,4}', 'numberOfDinghies': r'\d{1,2}', 'capacityOfDinghies': r'\d{1,3}', 'colorOfDinghies': r'[A-Z ]{1,20}', 'coveredDinghies': r'true|false',
    'suppRemarksExtended': r'[a-zA-Z0-9: ]{1,500}', 'pilotInCommandExtended': r'[a-zA-Z0-9: ]{1,201}', 'altDestination1': r'[A-Z0-9]{2,5}', 'altDestination2': r'[A-Z0-9]{2,5}',
    'speedKnots': r'[1-9]\d{0,3}', 'speedMach': r'\d\.\d\d', 'altitudeTypeF': r'\d{1,3}', 'altitudeTypeA': r'\d{1,3}', 'altitudeTypeS': r'\d{4}', 'altitudeTypeM': r'\d{4}',
    'altitudeVFR': r'.*', 'altitudeVFRFL': r'\d{1,3}', 'type': r'ICAO', 'webUserName': r'.*', 'includeCodedMessages': r'true|false'}


def now():
    return datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def answer(self, status, kind, text):
        data = text.encode()
        self.send_response(status)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        print('  ->', status, text[:300], flush=True)

    def do_GET(self):
        if self.path in ('/last', '/log'):
            data = json.dumps(last if self.path == '/last' else log).encode()
            if self.path == '/log':
                log.clear()
            self.send_response(200)
            self.end_headers()
            self.wfile.write(data)
        elif self.path.startswith('/autorouter/'):
            self.do_POST()
        else:
            self.answer(404, 'text/plain', 'POST only')

    def do_PUT(self):
        self.do_POST()

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode('utf-8')
        last.clear()
        last.update(path=self.path, body=body, headers={k: v for k, v in self.headers.items() if k != 'Authorization'})
        log.append([self.command, self.path, re.sub(r'client_secret=[^&]*', 'client_secret=...', body)])
        print('\n' + self.command + ' ' + self.path + '\n  ' + re.sub(r'client_secret=[^&]*', 'client_secret=...', re.sub(r'password="[^"]*"', 'password="..."', body))[:3000], flush=True)
        path = self.path.strip('/').split('/')
        handler = {'template': self.template, 'faa': self.faa, 'nm': self.nm, 'naips': self.naips, 'autorouter': self.autorouter}.get(path[0])
        if handler is None:
            return self.answer(404, 'text/plain', 'no such service')
        try:
            handler(path, body)
        except ET.ParseError as e:
            self.answer(400, 'text/plain', 'not XML: %s' % e)

    def basic(self):
        ok = self.headers.get('Authorization') == 'Basic ' + base64.b64encode(f'{USER}:{PASSWORD}'.encode()).decode()
        if not ok:
            self.answer(401, 'text/plain', 'who are you?')
        return ok

    def special(self, acid):
        """the cases every service has; True = answered"""
        if acid.endswith('SLOW'):
            time.sleep(5)
        if acid.endswith('DROP'):
            self.close_connection = True
            self.connection.close()
            print('  -> cut', flush=True)
            return True
        if acid.endswith('ERR'):
            self.answer(500, 'text/plain', 'internal error')
            return True
        return False

    def template(self, path, body):
        if not self.basic():
            return
        if path[-1] == 'cancel':
            return self.answer(200, 'application/json', json.dumps({'accepted': True, 'message': 'Cancelled'}))
        d = json.loads(body)
        acid = d['fpl'].split('-')[1]
        if self.special(acid):
            return
        if acid.endswith('REJ'):
            return self.answer(200, 'application/json', json.dumps({'accepted': False, 'message': 'The mock server rejects ' + acid}))
        self.answer(200, 'application/json', json.dumps({'accepted': True, 'id': 'T/1 ' + acid, 'message': 'Taken by the mock server'}))

    def faa(self, path, body):
        if not self.basic():
            return
        q = dict(urllib.parse.parse_qsl(body, keep_blank_values=True))

        def no(*messages):
            coded = [{'code': 'MOCK', 'message': m} for m in messages]
            self.answer(200, 'application/json', json.dumps({'returnStatus': False, 'returnMessage': [], 'returnCodedMessage': coded, 'versionStamp': None, 'flightIdentifier': None}))

        def yes(number):
            stamp = datetime.now(timezone.utc).strftime('%Y%m%d%H%M%S%f')[:17]
            self.answer(200, 'application/json', json.dumps({'returnStatus': True, 'returnMessage': [], 'returnCodedMessage': [], 'versionStamp': stamp,
                                                             'flightIdentifier': number, 'beaconCode': None, 'isAdizPenetrated': None}))
        if path[-1] == 'file':
            bad = [f'{k} is missing' for k in FAA if k not in q]
            for k, v in q.items():
                p = FAA.get(k) or FAA_OPTIONAL.get(k)
                if p is None:
                    bad.append(f'{k} is not a field')
                elif not re.fullmatch(p, v):
                    bad.append(f'{k} is not valid: {v}')
            if sum(k.startswith('altitude') for k in q) != 1 or sum(k.startswith('speed') for k in q) != 1:
                bad.append('one altitude and one speed')
            if bad:
                return no(*bad)
            if self.special(q['aircraftIdentifier']):
                return
            if q['aircraftIdentifier'].endswith('REJ'):
                return no('The mock server rejects ' + q['aircraftIdentifier'], 'and a second reason')
            number = '%d_%d_%d' % (len(filed) + 1, 717225, 11803)
            filed[number] = 'PROPOSED'
            return yes(number)
        number, what = path[-2], path[-1]
        need, then = {'cancel': ('PROPOSED', 'CANCELLED'), 'activate': ('PROPOSED', 'ACTIVE'), 'close': ('ACTIVE', 'CLOSED')}.get(what, (None, None))
        if filed.get(number) != need or need is None:
            return no(f'{number} is {filed.get(number)}: can not {what}')
        if what == 'activate' and not (re.fullmatch(r'\d{17}', q.get('versionStamp', '')) and 'actualDepartureInstant' in q):
            return no('versionStamp and actualDepartureInstant are needed')
        filed[number] = then
        yes(number)

    def nm(self, path, body):
        root = ET.fromstring(body)
        ident = root.find(f'{FFICE}flight/{FX}flightIdentification')
        acid = ident.findtext(f'{FX}aircraftIdentification')
        kind = root.findtext(f'{FFICE}type')
        if self.special(acid):
            return
        status, why = 'ACK', ''
        if ident.find(f'{FX}gufi') is None or (kind == 'FILED_FLIGHT_PLAN' and root.findtext(f'{FFICE}operatorFlightPlanVersion') is None):
            status, why = 'REJ', 'GUFI and operator flight plan version are mandatory'
        elif acid.endswith('REJ'):
            status, why = 'REJ', 'ROUTE165: THE DCT SEGMENT &lt;MOCK&gt; IS TOO LONG'
        elif acid.endswith('MAN'):
            status = 'MAN'
        expl = f'<f:explanation>{why}</f:explanation>' if why else ''
        self.answer(200, 'application/xml', f'<?xml version="1.0"?><f:FficeMessage xmlns:f="http://www.fixm.aero/app/ffice/1.1"><f:submissionStatus>{expl}<f:value>{status}</f:value>'
                    f'</f:submissionStatus><f:timestamp>{now()}</f:timestamp><f:type>SUBMISSION_RESPONSE</f:type><f:uniqueMessageIdentifier codeSpace="urn:uuid">{uuid.uuid4()}'
                    '</f:uniqueMessageIdentifier></f:FficeMessage>')

    def naips(self, path, body):
        rqs = ET.fromstring(body).find(f'{SOAP}Body')[0]

        def rsp(status, inner=''):
            self.answer(200, 'text/xml', f'<?xml version="1.0"?><S:Envelope xmlns:S="http://schemas.xmlsoap.org/soap/envelope/"><S:Body><ns2:submit-icao-fn-rsp '
                        f'xmlns:ns2="http://www.airservicesaustralia.com/naips/xsd" status="{status}">{inner}</ns2:submit-icao-fn-rsp></S:Body></S:Envelope>')
        if rqs.tag != NP + 'submit-icao-fn-rqs' or self.headers.get('SOAPAction') is None:
            return self.answer(500, 'text/xml', '<S:Envelope xmlns:S="http://schemas.xmlsoap.org/soap/envelope/"><S:Body><S:Fault><faultcode>S:Client</faultcode>'
                               '<faultstring>Cannot find dispatch method</faultstring></S:Fault></S:Body></S:Envelope>')
        if (rqs.get('requestor'), rqs.get('password')) != (USER.upper(), PASSWORD):
            return rsp('INVALID_ACCOUNT', '<ns2:info>Unknown user or password</ns2:info>')
        acid = rqs.findtext(f'{NP}flight-notif/{NP}stage/{NP}acid')
        if self.special(acid):
            return
        if acid.endswith('REJ'):
            return rsp('INVALID', '<ns2:info>Route: unknown waypoint &lt;MOCK&gt;</ns2:info>')
        if acid.endswith('MAN'):
            return rsp('QUEUED')
        rsp('SUCCESS', f'<ns2:fpl-text>(FPL-{acid}-VG&#13;\n-MOCK)</ns2:fpl-text>')

    def autorouter(self, path, body):
        """autorouter.aero/wiki/api: oauth2/token, router, router/<id>, flightplan/validate, flightplan/file/<id>[/cancel|/delay]"""
        def js(status, d):
            self.answer(status, 'application/json', json.dumps(d))

        def error(status, code, text, data=None):
            js(status, {'error': text, 'code': code, 'data': data, 'retryable': status == 503})
        url = urllib.parse.urlsplit('/'.join(path[1:]))
        what, method = url.path.split('/'), self.command
        if what == ['oauth2', 'token']:
            q = dict(urllib.parse.parse_qsl(body))
            if q.get('grant_type') != 'client_credentials' or (q.get('client_id'), q.get('client_secret')) != (USER, PASSWORD):
                return js(401, {'error': 'invalid_client', 'error_description': 'The client credentials are invalid'})
            t = uuid.uuid4().hex
            tokens[t] = True
            return js(200, {'access_token': t, 'expires_in': 3600, 'token_type': 'Bearer', 'scope': None})
        t = self.headers.get('Authorization', '')[7:]
        if not tokens.get(t):
            return self.answer(403, 'text/plain', '')
        if what == ['flightplan', 'validate'] and method == 'GET':
            fpl = dict(urllib.parse.parse_qsl(url.query)).get('fpl', '')
            acid = fpl.split('-')[1] if fpl.startswith('(FPL-') and fpl.endswith(')') else ''
            if self.special(acid):
                return
            if acid.endswith('REJ') or not acid:
                return js(200, {'validation': 'PROF206: THE DCT SEGMENT <MOCK> IS NOT AVAILABLE\nROUTE52: A SECOND REASON'})
            return js(200, {'validation': 'NO ERRORS'})
        if what[0] == 'router' and method in ('POST', 'PUT'):
            d = json.loads(body)
            acid = d.get('fpl', '').split('-')[1] if '-' in d.get('fpl', '') else ''
            if not re.fullmatch(r'\(FPL-.*-E/.*\)', d.get('fpl', '')) or not isinstance(d.get('departuretime'), int):
                return error(400, None, 'Flight plan missing')
            if method == 'POST' and len(what) == 1:
                if acid.endswith('EXP') and tokens.get('exp') is None:
                    tokens['exp'], tokens[t] = False, False
                    return self.answer(403, 'text/plain', '')
                if acid.endswith('BUSY'):
                    return error(503, 'ROUTER_BUSY', 'The routing engine is at capacity')
                if d.get('aircraftid') == 404:
                    return error(404, None, 'Aircraft not found')
                r = '%s-%s-%s' % (d['departure'], d['destination'], uuid.uuid4().hex[:13])
                routes[r] = None
                form = len(routes) % 3        # the documentation does not say which: all three
                return self.answer(200, 'application/json', [json.dumps(r), json.dumps({'routeid': r}), r][form])
            if method == 'PUT' and len(what) == 2 and what[1] in routes:
                routes[what[1]] = d
                return js(200, {'status': 'success'})
            return error(400, None, 'Route not found')
        if what[:2] == ['flightplan', 'file'] and len(what) == 3 and method == 'POST':
            d = json.loads(body)
            if not routes.get(what[2]):
                return error(404, 'ROUTE_NOT_FOUND', 'Route could not be accessed')
            if not isinstance(d.get('briefing'), dict) or 'requested' not in d['briefing']:
                return error(400, 'INVALID_BRIEFING', 'Briefing information missing')
            acid = d['fpl'].split('-')[1]
            if self.special(acid):
                return
            for end, status, code, text, data in [
                    ('REJ', 422, 'FILING_REJECTED', 'PROF206: THE DCT SEGMENT <MOCK> IS NOT AVAILABLE\nROUTE52: A SECOND REASON', {'ifpserrors': []}),
                    ('DUP', 409, 'DUPLICATE_FILING', 'A matching flight plan is already active', {'fplid': 1234}),
                    ('LOST', 500, 'PERSIST_FAILED', 'Filed, but the record could not be stored', None),
                    ('OFF', 503, 'EUROCONTROL_UNAVAILABLE', 'Eurocontrol could not be reached', None)]:
                if acid.endswith(end):
                    return error(status, code, text, data)
            n = 2763 + len(plans)
            plans[str(n)] = {'flightplanid': n, 'status': 'manual_correction' if acid.endswith('MAN') else 'filed', 'eobt': routes[what[2]]['departuretime'], 'callsign': acid}
            return js(200, {'flightid': n, 'trackingkey': 'L5ZS', 'queued': acid.endswith('MAN')})
        if what[:2] == ['flightplan', 'file'] and len(what) >= 3 and what[2] in plans:
            p, q = plans[what[2]], dict(urllib.parse.parse_qsl(body))
            if len(what) == 3 and method == 'GET':
                r = dict(p)
                if p['status'] == 'manual_correction':
                    p['status'] = 'filed'       # the person is done by the next question
                return js(200, r)
            if what[3:] == ['cancel'] and q.get('reason'):
                p['status'] = 'cancelled'
                return js(200, {'status': 'success'})
            if what[3:] == ['delay'] and q.get('neweobt', '').isdigit():
                if p['callsign'].endswith('NODLA'):
                    return error(422, 'FILING_REJECTED', 'The mock server refuses the delay')
                p['eobt'] = int(q['neweobt'])
                return js(200, {'status': 'success'})
            return error(400, None, 'No reason supplied')
        error(404, None, 'not found')


if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
    print(f'Mock flight plan services on http://127.0.0.1:{port} (template, faa/rest, nm, naips, autorouter). Nothing is filed anywhere.', flush=True)
    ThreadingHTTPServer(('127.0.0.1', port), Handler).serve_forever()
