// Copyright Epic Games, Inc. All Rights Reserved.
"use strict"

$(async () => {

	const $ldapForm = $('.login-form .ldap-form');

	const clearError = () => $('#login-error').hide();

	const $nameInput = $('input[name=user]', $ldapForm).on('input', clearError);
	const $passwordInput = $('input[name=password]', $ldapForm).on('input', clearError);

	const $oktaForm = $('.login-form .okta-form');

	// Preserve any hash from the URL so it survives the LDAP redirect.
	// The Okta flow bounces through the server, which doesn't pass the hash
	// along — the redirect there is best-effort.
	if (window.location.hash) {
		try {
			sessionStorage.setItem('robomerge_auth_hash', window.location.hash);
		} catch (e) {
			console.warn('Failed to preserve hash on login page:', e);
		}
	}

	const signInMethod = await $.get('/signInMethod');

	if (signInMethod.okta) {
		$oktaForm.show();
		$('html').show();

		// Inline `onclick=` would trip strict CSPs (script-src without
		// unsafe-inline / unsafe-hashes). Bind here instead.
		$('.okta-signin-button', $oktaForm).on('click', () => {
			const urlParams = new URLSearchParams(window.location.search);
			const redirectAfterLogin = urlParams.has("redirect")
				? decodeURIComponent(urlParams.get("redirect"))
				: '/';
			window.location = '/oktaStart?redirect=' + encodeURIComponent(redirectAfterLogin);
		});
	}

	if (signInMethod.ldap) {
		if (!signInMethod.okta) {
			$('html').show();
		}
		$ldapForm.show();
	}

	$ldapForm.on('submit', () => {
		const $submitButton = $('button', $ldapForm).prop('disabled', true).text('Signing in ...');

		// clear auth on attempt to log in
		document.cookie = 'auth=;';

		const postData = {
			user: $nameInput.val(),
			password: $passwordInput.val()
		};

		$.post('/dologin', postData)
		.then((token) => {
			// win!
			clearError();

			// Check to see if we have a redirect request from the website
			var urlParams = new URLSearchParams(window.location.search);
			var redirectString = "/"
			if (urlParams.has("redirect")) {
				redirectString = decodeURIComponent(urlParams.get("redirect"))
			}

			// Retrieve preserved hash from sessionStorage
			let preservedHash = '';
			try {
				const hash = sessionStorage.getItem('robomerge_auth_hash');
				if (hash) {
					preservedHash = hash;
					sessionStorage.removeItem('robomerge_auth_hash');
				}
			} catch (e) {
				console.warn('Failed to retrieve preserved hash:', e);
			}

			document.cookie = `auth=${token}; secure=true`;

			window.location = window.origin + redirectString + preservedHash

		}, (xhr, status, error) => {
			// bad luck
			$submitButton.prop('disabled', false).text('Sign in');
			$passwordInput.focus();

			$('#login-error')
			.text(error === 'Unauthorized' ? 'Invalid username or password!' : 'Failed to authenticate, please try later')
			.show();
		});

		return false;
	});
});

