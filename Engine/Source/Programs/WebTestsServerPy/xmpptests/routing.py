from django.urls import re_path

from . import consumers

# FXmppServer builds the websocket url as "<ServerAddr>:<ServerPort>" without a path, so XMPP is served from the root
websocket_urlpatterns = [
    re_path(r"^/?$", consumers.XmppConsumer.as_asgi()),
]
