#!/bin/sh
#######################################################
# Test authorization func
#######################################################

TC=$1
rsa_privkey_enc_256_pnk_rsa()
{
	echo $RANDOM > Nonce.bin
	Nonce=`hexdump -C Nonce.bin`
	crypto_kcapi pnk-rsa --enc --privkey data/rsa_private_key512_encrypted.der -in Nonce.bin -out EncNonce.bin
	EncNonce=`hexdump -C EncNonce.bin`
	crypto_kcapi rsa --dec --pubkey data/rsa_public_key512.der -in EncNonce.bin -out DecNonce.bin
	DecNonce=`hexdump -C DecNonce.bin`
	# echo "Nonce:$Nonce,EncNonce:$EncNonce,DecNonce:$DecNonce"
	cmp Nonce.bin DecNonce.bin
	if [ $? -ne 0 ]; then
		echo "pnk app stop"
		exit 1
	else
		echo "pnk app runing"
	fi
}

if [ "x$TC" == "x" -o "$TC" == "rsa_privkey_enc_256_pnk_rsa" ]; then
	rsa_privkey_enc_256_pnk_rsa
fi

rsa_privkey_enc_256_psk0_rsa()
{
	echo $RANDOM > Nonce.bin
	Nonce=`hexdump -C Nonce.bin`
	crypto_kcapi psk0-rsa --enc --privkey data/rsa_private_key512_encrypted.der -in Nonce.bin -out EncNonce.bin
	EncNonce=`hexdump -C EncNonce.bin`
	crypto_kcapi rsa --dec --pubkey data/rsa_public_key512.der -in EncNonce.bin -out DecNonce.bin
	DecNonce=`hexdump -C DecNonce.bin`
	# echo "Nonce:$Nonce,EncNonce:$EncNonce,DecNonce:$DecNonce"
	cmp Nonce.bin DecNonce.bin
	if [ $? -ne 0 ]; then
		echo "psk0 app stop"
		exit 1
	else
		echo "psk0 app runing"
	fi
}

if [ "x$TC" == "x" -o "$TC" == "rsa_privkey_enc_256_psk0_rsa" ]; then
	rsa_privkey_enc_256_psk0_rsa
fi

rsa_privkey_enc_256_psk1_rsa()
{
	echo $RANDOM > Nonce.bin
	Nonce=`hexdump -C -C Nonce.bin`
	crypto_kcapi psk1-rsa --enc --privkey data/rsa_private_key512_encrypted.der $OTHER_OPT -in Nonce.bin -out EncNonce.bin
	EncNonce=`hexdump -C EncNonce.bin`
	crypto_kcapi rsa --dec --pubkey data/rsa_public_key512.der -in EncNonce.bin -out DecNonce.bin
	DecNonce=`hexdump -C DecNonce.bin`
	# echo "Nonce:$Nonce,EncNonce:$EncNonce,DecNonce:$DecNonce"
	cmp Nonce.bin DecNonce.bin
	if [ $? -ne 0 ]; then
		echo "psk1 app stop"
		exit 1
	else
		echo "psk1 app runing"
	fi
}

if [ "x$TC" == "x" -o "$TC" == "rsa_privkey_enc_256_psk1_rsa" ]; then
	rsa_privkey_enc_256_psk1_rsa
fi

rsa_privkey_enc_256_psk2_rsa()
{
	echo $RANDOM > Nonce.bin
	Nonce=`hexdump -C Nonce.bin`
	crypto_kcapi psk2-rsa --enc --privkey data/rsa_private_key512_encrypted.der -in Nonce.bin -out EncNonce.bin
	EncNonce=`hexdump -C EncNonce.bin`
	crypto_kcapi rsa --dec --pubkey data/rsa_public_key512.der -in EncNonce.bin -out DecNonce.bin
	DecNonce=`hexdump -C DecNonce.bin`
	# echo "Nonce:$Nonce,EncNonce:$EncNonce,DecNonce:$DecNonce"
	cmp Nonce.bin DecNonce.bin
	if [ $? -ne 0 ]; then
		echo "psk2 app stop"
		exit 1
	else
		echo "psk2 app runing"
	fi
}

if [ "x$TC" == "x" -o "$TC" == "rsa_privkey_enc_256_psk2_rsa" ]; then
	rsa_privkey_enc_256_psk2_rsa
fi

rsa_privkey_enc_256_psk3_rsa()
{
	echo $RANDOM > Nonce.bin
	Nonce=`hexdump -C Nonce.bin`
	crypto_kcapi psk3-rsa --enc --privkey data/rsa_private_key512_encrypted.der -in Nonce.bin -out EncNonce.bin
	EncNonce=`hexdump -C EncNonce.bin`
	crypto_kcapi rsa --dec --pubkey data/rsa_public_key512.der -in EncNonce.bin -out DecNonce.bin
	DecNonce=`hexdump -C DecNonce.bin`
	# echo "Nonce:$Nonce,EncNonce:$EncNonce,DecNonce:$DecNonce"
	cmp Nonce.bin DecNonce.bin
	if [ $? -ne 0 ]; then
		echo "psk3 app stop"
		exit 1
	else
		echo "psk3 app runing"
	fi
}

if [ "x$TC" == "x" -o "$TC" == "rsa_privkey_enc_256_psk3_rsa" ]; then
	rsa_privkey_enc_256_psk3_rsa
fi

