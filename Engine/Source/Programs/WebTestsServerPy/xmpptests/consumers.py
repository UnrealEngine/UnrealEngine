import base64
import uuid
import xml.etree.ElementTree as ElementTree
from xml.sax.saxutils import escape, quoteattr

from channels.generic.websocket import WebsocketConsumer

NS_FRAMING = "urn:ietf:params:xml:ns:xmpp-framing"
NS_SASL = "urn:ietf:params:xml:ns:xmpp-sasl"
NS_BIND = "urn:ietf:params:xml:ns:xmpp-bind"
NS_STREAMS = "http://etherx.jabber.org/streams"
NS_CLIENT = "jabber:client"

# Tests pick a scenario through the user name they log in with
SCENARIO_STOP_RESPONDING_AFTER_LOGIN = "stop_responding_after_login"
SCENARIO_CLOSE_AFTER_LOGIN = "close_after_login"


def local_name(tag):
    return tag.rsplit("}", 1)[-1]


def find_child(element, name):
    for child in element:
        if local_name(child.tag) == name:
            return child
    return None


class XmppConsumer(WebsocketConsumer):
    """
    Minimal XMPP over WebSocket (RFC 7395) server for the XMPP client tests.
    Supports SASL PLAIN, resource binding, empty results for any IQ get/set (which includes XMPP pings)
    and echoing messages back to the sender.
    """

    def connect(self):
        self.domain = "localhost"
        self.user = ""
        self.jid = ""
        self.authenticated = False
        self.stopped_responding = False

        # Select the "xmpp" subprotocol like a real XMPP over WebSocket server (RFC 7395). libwebsockets clients only accept
        # it when "xmpp" is in their protocols, see WebSockets.DefaultProtocols in the tests.
        self.accept("xmpp" if "xmpp" in self.scope.get("subprotocols", []) else None)

    def disconnect(self, close_code):
        pass

    def receive(self, text_data=None, bytes_data=None):
        if self.stopped_responding:
            # Behave like a connection that died without a FIN: keep the socket open but never answer
            return

        data = text_data if text_data is not None else bytes_data.decode("utf-8")
        try:
            element = ElementTree.fromstring(data)
        except ElementTree.ParseError:
            return

        name = local_name(element.tag)
        if name == "open":
            self.handle_open(element)
        elif name == "close":
            self.send(text_data='<close xmlns="%s"/>' % NS_FRAMING)
            self.close()
        elif name == "auth":
            self.handle_auth(element)
        elif name == "iq":
            self.handle_iq(element)
        elif name == "message":
            self.handle_message(element)

    def handle_open(self, element):
        self.domain = element.get("to", self.domain)
        self.send(text_data='<open xmlns="%s" from=%s id=%s version="1.0" xml:lang="en"/>' % (
            NS_FRAMING, quoteattr(self.domain), quoteattr(uuid.uuid4().hex)))

        # The stream restarts after SASL, the second set of features offers resource binding
        if self.authenticated:
            features = '<bind xmlns="%s"/>' % NS_BIND
        else:
            features = '<mechanisms xmlns="%s"><mechanism>PLAIN</mechanism></mechanisms>' % NS_SASL
        self.send(text_data='<stream:features xmlns:stream="%s">%s</stream:features>' % (NS_STREAMS, features))

    def handle_auth(self, element):
        # PLAIN payload is "authzid\0authcid\0password"
        credentials = base64.b64decode(element.text or "").split(b"\0")
        if element.get("mechanism") != "PLAIN" or len(credentials) != 3:
            self.send(text_data='<failure xmlns="%s"><not-authorized/></failure>' % NS_SASL)
            return

        self.user = credentials[1].decode("utf-8")
        self.authenticated = True
        self.send(text_data='<success xmlns="%s"/>' % NS_SASL)

    def handle_iq(self, element):
        iq_id = element.get("id", "")
        iq_type = element.get("type", "")

        bind = find_child(element, "bind")
        if bind is not None and iq_type == "set":
            resource = find_child(bind, "resource")
            resource_text = resource.text if resource is not None and resource.text else uuid.uuid4().hex
            self.jid = "%s@%s/%s" % (self.user, self.domain, resource_text)
            self.send(text_data='<iq xmlns="%s" type="result" id=%s><bind xmlns="%s"><jid>%s</jid></bind></iq>' % (
                NS_CLIENT, quoteattr(iq_id), NS_BIND, escape(self.jid)))
            self.apply_scenario_after_login()
        elif iq_type in ("get", "set"):
            self.send(text_data='<iq xmlns="%s" type="result" id=%s from=%s to=%s/>' % (
                NS_CLIENT, quoteattr(iq_id), quoteattr(self.domain), quoteattr(self.jid)))

    def handle_message(self, element):
        body = find_child(element, "body")
        if body is None:
            return

        recipient = element.get("to", self.jid)
        self.send(text_data='<message xmlns="%s" from=%s to=%s id=%s><body>%s</body></message>' % (
            NS_CLIENT, quoteattr(recipient), quoteattr(self.jid), quoteattr(uuid.uuid4().hex), escape(body.text or "")))

    def apply_scenario_after_login(self):
        if self.user == SCENARIO_STOP_RESPONDING_AFTER_LOGIN:
            self.stopped_responding = True
        elif self.user == SCENARIO_CLOSE_AFTER_LOGIN:
            self.close()
